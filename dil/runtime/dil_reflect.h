// DIL reflection: a component's properties and callbacks, by name.
//
// Only preview builds have any of this. dilc emits the tables inside
// `#ifdef DIL_PREVIEW`, which the desktop preview defines and a device build
// never does, so on Android the whole thing preprocesses away -- no tables, no
// thunks, no strings, and no extra slot in dil::Component's vtable.
//
// It exists because a host that did not compile a screen still has to be able
// to work with it: the preview's panel edits properties and logs callbacks
// without knowing a single C++ type from the .dil, and a hot reload snapshots
// values by name and type so they survive a reload.
//
// Writes go through the generated set_<name>(), never at the member, so a write
// dirties exactly the slots dilc worked out it should and the screen updates the
// way it would if the app had done it.
#pragma once

#include <stdint.h>
#include <string.h>

#include <string>

#include "dil/runtime/dil.h"

namespace dil {

enum class ValueType : uint8_t { Int, Real, Bool, String, Color, Enum, Struct, List };

// Spelled as the .dil spells them.
inline const char* value_type_name(ValueType t)
{
    switch (t)
    {
    case ValueType::Int:    return "int";
    case ValueType::Real:   return "real";
    case ValueType::Bool:   return "bool";
    case ValueType::String: return "string";
    case ValueType::Color:  return "color";
    case ValueType::Enum:   return "enum";
    case ValueType::Struct: return "struct";
    default:                return "list";
    }
}

// An enum, a struct or a list, described for a host that never saw its C++ type.
// dilc emits one per type a screen's properties and callbacks reach, each behind a
// function, so a struct can hold a list of itself.
struct TypeDesc;
using TypeDescFn = const TypeDesc* (*)();

struct EnumItemDesc
{
    const char* name;
    int         value;
};

struct FieldDesc
{
    const char* name;   // as the .dil writes it
    ValueType   type;
    TypeDescFn  desc;   // for an enum, a struct or a list; null otherwise
};

struct TypeDesc
{
    ValueType           kind;          // Enum, Struct or List
    const char*         name;          // as the .dil writes it: "Mood", "point", "list<int>"
    const EnumItemDesc* items;         // Enum
    int                 item_count;
    const FieldDesc*    fields;        // Struct
    int                 field_count;
    ValueType           elem_type;     // List
    TypeDescFn          elem;          // List, when its element is an enum, a struct or a list
};

// A property's value, tagged. Small and copyable rather than clever: there are a
// handful of these per frame, in a tool. An enum is its number, with `desc` to
// name it; a struct is its fields and a list its elements, both in `items`.
struct Value
{
    ValueType   type = ValueType::Int;
    int         i    = 0;
    double      r    = 0.0;   // a .dil's real is a double (dilc review 2026-10-28)
    bool        b    = false;
    Color       c{};
    std::string s;

    const TypeDesc*    desc = nullptr;   // Enum, Struct, List
    std::vector<Value> items;            // Struct: one per field, in order; List: the elements

    Value() = default;
    explicit Value(int v)                : type(ValueType::Int),    i(v) {}
    explicit Value(double v)             : type(ValueType::Real),   r(v) {}
    explicit Value(float v)              : type(ValueType::Real),   r(v) {}
    explicit Value(bool v)               : type(ValueType::Bool),   b(v) {}
    explicit Value(Color v)              : type(ValueType::Color),  c(v) {}
    explicit Value(const std::string& v) : type(ValueType::String), s(v) {}

    // Deliberately lenient: a panel that edits an int should still be able to
    // hand it back to a real property without the caller checking first.
    int         as_int()    const { return type == ValueType::Real ? (int)r : i; }
    double      as_real()   const { return type == ValueType::Int ? (double)i : r; }
    bool        as_bool()   const { return b; }
    Color       as_color()  const { return c; }
    const std::string& as_string() const { return s; }
};

// ---- between C++ values and Values ------------------------------------------------
//
// Generated code converts enums, structs and lists with functions of these names
// of its own; these are the primitives underneath. Coming back, a Value of the
// wrong type leaves the target as it was, except that an int and a real go into
// each other, as the panel's number editors need.

inline Value to_value(int v)                { return Value(v); }
inline Value to_value(float v)              { return Value(v); }
inline Value to_value(double v)             { return Value(v); }
inline Value to_value(bool v)               { return Value(v); }
inline Value to_value(Color v)              { return Value(v); }
inline Value to_value(const std::string& v) { return Value(v); }

inline void from_value(const Value& x, int& v)
{
    if (x.type == ValueType::Int || x.type == ValueType::Real)
        v = x.as_int();
}
inline void from_value(const Value& x, float& v)
{
    if (x.type == ValueType::Int || x.type == ValueType::Real)
        v = (float)x.as_real();
}
inline void from_value(const Value& x, double& v)
{
    if (x.type == ValueType::Int || x.type == ValueType::Real)
        v = x.as_real();
}
inline void from_value(const Value& x, bool& v)
{
    if (x.type == ValueType::Bool)
        v = x.b;
}
inline void from_value(const Value& x, Color& v)
{
    if (x.type == ValueType::Color)
        v = x.c;
}
inline void from_value(const Value& x, std::string& v)
{
    if (x.type == ValueType::String)
        v = x.s;
}

// A struct's field by name, or null. Fields are matched by name rather than
// position, so a value survives its struct gaining or reordering fields.
inline const Value* field_of(const Value& x, const char* name)
{
    if (x.type != ValueType::Struct || !x.desc)
        return nullptr;
    for (int k = 0; k < x.desc->field_count && k < (int)x.items.size(); ++k)
        if (strcmp(x.desc->fields[k].name, name) == 0)
            return &x.items[(size_t)k];
    return nullptr;
}

// An enum value's name, or null. Enum values travel by name for the same reason.
inline const char* enum_name_of(const Value& x)
{
    if (x.type != ValueType::Enum || !x.desc)
        return nullptr;
    for (int k = 0; k < x.desc->item_count; ++k)
        if (x.desc->items[k].value == x.i)
            return x.desc->items[k].name;
    return nullptr;
}

// Whether a value of one type can go where the other was: the same kind and, for
// an enum, a struct or a list, the same name.
inline bool same_type(ValueType a, const TypeDesc* ad, ValueType b, const TypeDesc* bd)
{
    if (a != b)
        return false;
    if (a != ValueType::Enum && a != ValueType::Struct && a != ValueType::List)
        return true;
    return ad && bd && strcmp(ad->name, bd->name) == 0;
}

// The type's zero, as a Value: what a list row the panel adds starts as. An enum
// starts at its first value, a struct with every field zero, a list empty.
Value default_value(ValueType type, TypeDescFn desc);

class Component;

// One declared property. `set` is null when the property is derived -- it has a
// binding of its own, so writing it would only be overwritten at the next
// recompute.
struct PropInfo
{
    const char* name;
    ValueType   type;
    bool        readonly;

    Value (*get)(const Component*);
    void  (*set)(Component*, const Value&);

    // An enum's, a struct's or a list's description; null for the rest.
    TypeDescFn desc;
};

// One property of a `global`. A global is static: there is no instance to pass,
// so these read and write it directly. Writing one bumps its version, and every
// component that reads it notices in its next sync().
struct GlobalPropInfo
{
    const char* name;
    ValueType   type;
    TypeDescFn  desc;

    Value (*get)();
    void  (*set)(const Value&);
};

struct GlobalInfo
{
    const char*           name;    // "Theme"
    const GlobalPropInfo* props;
    int                   prop_count;
};

// Where a callback goes when the host wants to hear about it.
using CallbackSink = void (*)(void* ctx, const char* name, const Value* args, int count);

struct CallbackInfo
{
    const char* name;
    int         param_count;

    // Hears the callback: `fn` gets its arguments as dil::Values. listen()
    // keeps one listener per callback for the whole program, the second call
    // replacing the first -- all a preview showing one instance needs.
    // attach() adds one on that instance beside every other listener (its
    // .dil handlers, a Connections, C++'s connects): dil::test's SignalSpy.
    // Disconnect what attach() answered to stop; the instance going drops it.
    void (*listen)(Component*, CallbackSink fn, void* ctx);
    Connection (*attach)(Component*, CallbackSink fn, void* ctx) = nullptr;
};

// One field of an element, as the runtime holds it. These belong to the runtime
// classes rather than to any one screen, so the tables live in dil_reflect.cpp
// and are complete by construction; see element_props().
//
// Mostly read-only: most of them are written by a binding, or by the layout
// pass, whenever something they depend on changes, so a value typed in here
// would be gone at the next recompute. `set` is non-null only for the
// appearance fields layout never touches -- see element_field_editable(),
// which the panel also checks, for whether this *instance*'s assignment
// leaves it free to type into.
struct ItemPropInfo
{
    const char* name;
    ValueType   type;
    bool        length;   // stored in surface pixels; divide by the scale for dp
    Value (*get)(const Item*);
    void  (*set)(Item*, const Value&) = nullptr;
};

// The fields of that kind of element ("Rectangle", "ScrollView", ...), and the
// ones every element has whatever its kind.
const ItemPropInfo* element_props(const char* kind, int& count);
const ItemPropInfo* common_props(int& count);

// What one frame cost, counted by the runtime. Reset by the host each frame.
struct Counters
{
    int measures = 0;        // measure()s worked out
    int arranges = 0;
    int measure_hits  = 0;   // measure()s answered with what was kept
    int arrange_skips = 0;   // arrange_to()s that left the item where it was
    int relayouts     = 0;   // dil::relayout() calls
    int relayout_alls = 0;   // dil::relayout_all() calls
    int view_places    = 0;  // ListView/GridView placements of every row
    int view_touch_ups = 0;  // ...and touch-ups of the copies that changed, instead
    int later_recomputes = 0;   // recomputes after held components' Dil.callLater() work ran
};

Counters& counters();

// List indexes that were out of range, as generated code reports them through
// dil::index_out_of_range(): "line 57: index 9, in a list of 3". Newest last;
// the last 32 are kept, for the panel to show.
const std::vector<std::string>& index_errors();
void                            clear_index_errors();

// One reactive slot, as dilc worked it out. This is the part of DIL that is
// otherwise invisible: what depends on what, and how many layout passes have to
// run before a binding can be evaluated.
struct SlotInfo
{
    const char* name;      // "taps", "band.color", "list.offset", "scale"
    int         level;     // layout passes that must run before evaluating it
    int         element;   // index into elements, or -1 for a component property
    bool        derived;   // it has a binding of its own
    bool        geometry;  // writing it invalidates the layout
    const char* field = nullptr;   // the element field this assigns, e.g. "color";
                                    // null unless this is a plain field assignment
};

// What a component did in the frame just drawn.
struct DebugState
{
    // The slots that were evaluated, one bit each, in the same order as the
    // slot table. Room for 512, which is more than dilc will emit for a screen
    // anyone can read.
    uint64_t dirty[8]     = {};
    int      layout_passes = 0;
    int      flushes       = 0;

    bool was_dirty(int slot) const
    {
        return slot >= 0 && slot < 512 && ((dirty[slot >> 6] >> (slot & 63)) & 1ull) != 0;
    }
};

// One element of the component's tree, in the order dilc flattened it: parents
// before children. `id` is what the .dil called it, or "" when it went unnamed.
struct ElementInfo
{
    const char* id;
    const char* kind;     // "Rectangle", "ScrollView", ... as written in the .dil
    int         parent;   // index into the table; -1 for the root
};

// One repeated block -- a `for`, an `if` branch, a Repeater, an
// Instantiator, a Loader's Component -- as dilc numbered it.
struct BlockInfo
{
    const char* name;      // its id, or "Repeater", "for c", "if3", ...
    int         parent;    // the block it is written in, or -1
    int         element;   // the element holding its copies, or -1
};

// How many copies a block has now, across every copy of the blocks around it:
// live, kept in its pool to be made again, and made and dropped so far.
struct BlockCount
{
    int live      = 0;
    int spare     = 0;
    int made      = 0;
    int dropped   = 0;
    int allocated = 0;   // times its pool asked the heap for memory
    int bytes     = 0;   // what one copy weighs
    int parked    = 0;   // set aside by a view for reuse, still whole
    int heap      = -1;  // what one copy holds on the heap besides, as measured; -1 unknown
};

// Bytes the process heap holds now, for measuring what making
// something allocates. Every module of the preview allocates from it.
size_t heap_in_use();

struct TypeInfo
{
    const char*         name;
    const PropInfo*     props;
    int                 prop_count;
    const CallbackInfo* callbacks;
    int                 callback_count;

    const ElementInfo*  elements;
    int                 element_count;

    // The element at that index, or null if there is none. Elements are private
    // members of the generated class, so this is the way in.
    Item* (*element_at)(Component*, int);

    // The reactive graph, and what it did in the last frame.
    const SlotInfo*    slots;
    int                slot_count;
    const DebugState* (*debug)(const Component*);

    // The blocks, and how many copies each has now; `out` has
    // block_count entries.
    const BlockInfo* blocks      = nullptr;
    int              block_count = 0;
    void (*block_counts)(const Component*, BlockCount* out) = nullptr;

    // The component an element of this one is an instance of, or null for a
    // plain element: how `#card/save` and a typed handle reach into it.
    Component* (*instance_at)(Component*, int) = nullptr;

    // What the component is built on, as written after its colon ("Button",
    // "Item", "TestCase"), for selectors that match a type or what derives it.
    const char* base = nullptr;

    const PropInfo* find_prop(const char* n) const
    {
        for (int k = 0; k < prop_count; ++k)
            if (props[k].name && n && strcmp(props[k].name, n) == 0)
                return &props[k];
        return nullptr;
    }

    // A signal by name: dil::test::Spy's way to observe one without knowing
    // this screen's C++ type -- listen() replaces whatever else was
    // externally attached to it (see CallbackInfo), which is nothing outside
    // the preview's inspector and dil::test, so a spy never fights the
    // screen's own `onClicked: { ... }`.
    const CallbackInfo* find_callback(const char* n) const
    {
        for (int k = 0; k < callback_count; ++k)
            if (callbacks[k].name && n && strcmp(callbacks[k].name, n) == 0)
                return &callbacks[k];
        return nullptr;
    }

    // An element by its .dil id, or -1: what dil::test's `#id` selector and
    // the inspector's element list both resolve against.
    int find_element(const char* id) const
    {
        for (int k = 0; k < element_count; ++k)
            if (elements[k].id && id && elements[k].id[0] && strcmp(elements[k].id, id) == 0)
                return k;
        return -1;
    }
};

// Whether this element's own assignment of `field_name` (if any) leaves it free
// for the inspector to type into: the field has a `set` (see ItemPropInfo) and,
// for this instance, dilc found no live binding recomputing it. A field never
// assigned at all is as free as a literal one -- nothing else will touch it
// either -- so this only says no when a slot for it exists and is derived.
inline bool element_field_editable(const TypeInfo& type, int element_index, const char* field_name)
{
    for (int i = 0; i < type.slot_count; ++i)
    {
        const SlotInfo& s = type.slots[i];
        if (s.element == element_index && s.field && strcmp(s.field, field_name) == 0)
            return !s.derived;
    }
    return true;
}

// ---- type names of live items (DIL_HOOKS) ----------------------------------------
//
// Generated constructors tag each element's item with its kind and, for a
// component's root, the component's name and what it is built on, so a
// `Button{text='OK'}` selector matches a Button and anything built on one,
// copies in repeated blocks included. ~Item forgets it (kinds_forget, dil.h).

void tag_kind(Item* it, const char* kind);
// The names `it` answers to, most derived first; null when it has none.
const std::vector<const char*>* kinds_of(const Item* it);
bool has_kind(const Item* it, const char* kind);

// The component whose root `it` is (the outermost one, when an instance's root
// is also its holder's root), or null: how a selector's `{prop=}` reaches a
// component's declared properties, and how the inspector names one.
void       tag_component(Item* root, Component* comp);
Component* component_of(const Item* it);

// A value as text, the way a selector's `{prop='v'}` and the inspector write
// it: 3, 0.5, true, #RRGGBB, an enum's name, a string as it is (no quotes).
std::string value_text(const Value& v);


} // namespace dil
