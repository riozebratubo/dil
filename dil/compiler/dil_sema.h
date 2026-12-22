// DIL compiler: name resolution, type checking, the layout model, and the
// dependency graph.
#pragma once

#include <cstdint>
#include <iosfwd>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "dil_ast.h"
#include "dil_req_ast.h"   // the requests a Request element names
#include "dil_qry_ast.h"   // the queries a Query element names

namespace dilc {

// Where a bound value ends up in the runtime.
enum class Sink
{
    Field,       // n.<field> = value
    Size,        // width:/height: -> <f>_mode, <f>_frac, <f>_off
    AlignEnum,   // a string literal -> dil::Align
    AxisEnum,    // a string literal -> dil::Axis
    ImageSrc,    // n.set_source(value), or pixels dilc embedded for a literal
    ImageDecode, // `decode:`, which tells dilc how to embed and emits nothing
    Accepted,    // a property DIL already does: read and checked, then dropped
    Tip,         // ToolTip.*: dil::tip_<field>(item, value), into a dil::TipAttached
    Piece,       // EditableToolBar.*: dil::toolbar_piece_<field>(item, value), into a dil::ToolPieceAttached
    Poll,        // what a pointer handler reports: read back each frame, never written
    DragActive,  // Drag.active: dil::drag_set_active(), so the drag starts at once
    Focus,       // focus: n.set_focus(value); read back polled, as has_focus()
    ItemRef,     // KeyNavigation.left and the rest: an element's id, wired in the constructor
    DragTarget,  // a MouseArea's drag.target: an element's id, wired in the constructor
    Sequence,    // a Shortcut's sequence and sequences: literals dilc reads into key combinations
    Accessor,    // a setter and a getter: n.set_text(value), read back polled as text()
    EchoEnum,    // echoMode: TextInput.Password ... -> dil::TextInput::EchoMode
    ImhFlags,    // inputMethodHints: Dil.Imh* joined with '|' -> a mask
    NotationEnum, // a DoubleValidator's notation -> dil::DoubleValidator::Notation
    Regex,       // regularExpression: a pattern dilc compiles into a dil::RegexProgram
    WrapEnum,    // a TextEdit's wrapMode: TextEdit.WordWrap ... -> dil::TextInput::WrapMode
    PolicyEnum,  // gesturePolicy: a literal -> dil::TapHandler::Policy
    ButtonsEnum, // acceptedButtons: button flags -> a mask
    VertEnum,    // orientation: Dil.Vertical / Dil.Horizontal -> a bool
    BarPolicyEnum, // a scroll bar's policy: ScrollBar.AsNeeded ... -> dil::ScrollBar::Policy
    BoundsEnum,    // boundsBehavior: Flickable.StopAtBounds ... -> dil::Flickable::Bounds
    FlickDirEnum,  // flickableDirection: Flickable.VerticalFlick ... -> dil::Flickable::Direction
    OriginEnum,  // transformOrigin: Item.TopLeft ... -> dil::TransformOrigin
    GradEnum,    // a Gradient's orientation: Gradient.Vertical / .Horizontal -> an angle
    TWrapEnum,   // a Text's wrapMode: Text.WordWrap ... -> dil::font::Wrap
    ElideEnum,   // a Text's elide: Text.ElideRight ... -> dil::font::Elide
    LineModeEnum, // lineHeightMode: Text.FixedHeight -> line_height_fixed
    SizeModeEnum, // fontSizeMode: Text.Fit ... -> font_size_mode, its number
    FormatEnum,  // textFormat: Text.RichText ... -> how dilc emits the text
    FillEnum,    // an Image's fillMode: Image.PreserveAspectFit ... -> dil::FillMode
    TileEnum,    // a BorderImage's tile mode: BorderImage.Repeat -> a flag
    CapEnum,     // a ShapePath's capStyle: ShapePath.RoundCap ... -> dil::Cap
    JoinEnum,    // a ShapePath's joinStyle: ShapePath.BevelJoin ... -> dil::Join
    RuleEnum,    // a ShapePath's fillRule: ShapePath.WindingFill -> dil::FillRule
    DashEnum,    // a ShapePath's strokeStyle: ShapePath.DashLine -> dashed, and the dasher linked
    ContainsEnum, // a Shape's containsMode: Shape.FillContains -> the fill hit test linked
    SpreadEnum,  // a ShapeGradient's spread: ShapeGradient.ReflectSpread -> dil::GradientSpread
    BlendEnum,   // layer.blendMode: Layer.Multiply ... -> dil::BlendMode
    EffectValue, // a ShaderEffect's vec2..vec4 uniform: dil::effect_put(&n.u[k], value)
    EffectSource, // a ShaderEffect's sampler: an Image, an item or a ShaderEffectSource, wired in the constructor
    FxEnum,      // layer.effect: Layer.Blur ... -> dil::EffectKind
    FxColor,     // layer.color: a colour, written into an EffectParams as a uint32
    MaskSource,  // layer.maskSource, MultiEffect.maskSource and .source: an item's id
    DirEnum,     // layoutDirection: Dil.LeftToRight / Dil.RightToLeft -> a bool
    FlowEnum,    // flow: Flow.LeftToRight / Flow.TopToBottom -> a bool
    Anchor,      // anchors.left and the rest, fill and centerIn: dilc resolves the
                 // line, the constructor wires it, and nothing recomputes it

    // The animation elements.
    AnimTarget,  // target and targets: element ids dilc resolves
    AnimProperty, // property and properties: names dilc resolves to typed writes
    EasingEnum,  // easing.type: Easing.OutBounce ... -> dil::Easing
    BezierCurve, // easing.bezierCurve: a literal list of numbers, six a segment
    RotDirEnum,  // a RotationAnimation's direction -> dil::RotationAnimation::Direction
    ActionValue, // a PropertyAction's value, evaluated when the action runs
    StateNames,  // a Transition's from and to: state names dilc reads now
    ScriptName,  // a ScriptAction's scriptName: a StateChangeScript dilc finds
    ReversingEnum, // a SmoothedAnimation's reversingMode -> dil::SmoothedAnimation::Reversing

    RoleEnum,    // Accessible.role: Accessible.Button ... -> dil::AccessibleRole
    CaseEnum,    // font.capitalization: Font.AllUppercase ... -> dil::Capitalization
    TStyleEnum,  // a Text's style: Text.Outline ... -> dil::TextStyle
    RenderEnum,  // a Text's renderType, written out: Text.DilRendering draws distance-field glyphs
};

struct PropSpec
{
    const char* name;       // as written in DIL
    TypeKind    type;       // a kind, not a Type: these tables are initialised before main()
    bool        length;     // the value is a length, evaluated in dp and scaled once
    bool        geometry;   // writing it invalidates the layout
    Sink        sink;
    const char* field;      // the runtime field, for Sink::Field

    // A list's element type, for the few properties that take one.
    TypeKind    elem = TypeKind::Unknown;

    // The DIL enum this property reads as, when a kind alone cannot say it:
    // a Request's `failure` is a ReqFailure, and the field behind it an int.
    // Reading one casts; nothing writes these.
    const char* enum_type = nullptr;

    // A native element's property of a `native type`: which one.
    const NativeTypeDecl* native = nullptr;
};

// The type a property takes, which for a list is the one its elements are.
Type spec_type(const PropSpec& s);

// Whether two specs write the same thing. `field` alone does not say: an
// anchor line's is its edge's letter, and anchors.horizontalCenter's "h" is
// also height's -- a state changing the height of an element that wrote
// `anchors.horizontalCenter` after `height:` took the anchor line for the
// element's own height binding, and left the state for the height it was
// built with instead of what the binding says by then (review 2026-11-15).
inline bool same_field(const PropSpec& a, const PropSpec& b)
{
    return a.sink == b.sink && std::string(a.field) == b.field;
}

// An enum whose value can be worked out while running as well as written
// literally. A component has no enum of its own to pass one through with, so
// the name travels as a string -- `property string echoMode: "Password"` --
// and whoever ends up writing it on the element maps it there and then. Only
// the enums that are one name for one value are here: a mask (a key's
// modifiers, `inputMethodHints`), a value dilc compiles into something else (a
// Text's `textFormat`, a Shortcut's sequence) and anything naming an element
// stay literal.
// One of the numbers for an enum's word: Text.ElideRight is 1. A number
// given to the property stands for that word (dilc review 2026-10-21d #1).
struct EnumNum
{
    int         n;
    const char* word;
};

struct EnumFamily
{
    Sink               sink;
    const char*        scope;   // what its names are written under, "" for bare words
    const char*        fn;      // the mapper dilc writes into the generated file
    const char*        type;    // what that mapper gives back
    const char* const* names;
    int                count;
    const EnumNum*     nums;    // the numbers, each to one of `names`
    int                num_count;
};

// The word number `n` stands for in `fam`, or empty when none does.
std::string enum_word_of_number(const EnumFamily& fam, long long n);

// The family a sink belongs to, or nullptr when its values stay literal.
const EnumFamily* enum_family(Sink s);

// Whether a property of this sink cannot be read or assigned while running:
// an enum with no family (or an alignment), a mask, a shortcut, an element.
// An enum with a family reads as its word and is written through its mapper.
bool unreadable_sink(Sink s);

// Whether `v` is one of `fam`'s names written out, which dilc reads now rather
// than leaving to the device.
bool enum_literal_form(const Expr& v, const EnumFamily& fam);

// The name a string stands for in `fam` -- "Password" as well as
// "TextInput.Password" -- or empty when it names nothing there.
std::string enum_word_of(const EnumFamily& fam, const std::string& text);

// One platform fact -- `Screen.width`, `Application.state`,
// `Clipboard.text` -- by its row in dilc's own table (dil_sema.cpp's
// kPlatform, which a Slot's platform_prop and an Expr's prop_index both hold).
// Declared here because dil_emit.cpp writes the same three strings the table
// carries and has no business keeping a second copy of them.
const char* platform_read_cxx(int prop);      // the C++ that reads it
// A global's input that is the active language rather than a platform fact
// (dTr() in its initialiser): versioned by dil::i18n::version().
constexpr int kLanguageInput = -2;
const char* platform_version_cxx(int prop);   // the counter a component compares against
std::string platform_label(int prop);         // "Screen.width", for a slot's name and the inspector

// A read of a layout result, recorded while checking and turned by the layout
// model into the geometry bindings that can change it.
struct GeoRead
{
    const Element* elem = nullptr;
    char           what = 0;   // 'x' 'y' 'w' 'h': resolved rect; 'W' 'H': a ScrollView's content size
    // Not the element's rect but that of what holds it while it runs: a
    // component root's `parent`.
    bool           of_parent = false;
    // Only polled once a frame, never a layout dependency: what an instance
    // measures to, read by a binding that is already measured late
    // (measures_instance). Its laid-out size is what changes when the
    // instance's insides settle, and nothing in this component's graph names
    // those insides -- `height: column.height` round a TextField would read as
    // a cycle through its own layout.
    bool           watch_only = false;
};

// One reactive slot: something that can be dirty.
struct Slot
{
    int  index     = 0;
    bool is_scale  = false;   // slot 0: the display scale
    bool is_bounds = false;   // slot 1: the host bounds the root is laid out into
    bool is_scroll = false;   // a ScrollView's scroll position, polled after tick()
    bool is_enabled = false;  // an element's effective `enabled`, polled after tick()
    bool is_shown   = false;  // ...and its effective `visible`, the same way
    bool is_poll    = false;  // what a pointer handler reports, polled after tick()
    // ...or, is_poll too, a member read through an element value: the base
    // (a component property or an element's id) and which member.
    const Expr* through_base   = nullptr;
    char        through_what   = 0;
    bool        through_window = false;
    // ...or a native object's property through a pointer ('N'): its getter
    // and type.
    std::string through_getter;
    Type        through_type;
    bool is_prop   = false;
    // The binding reads the very value it gives (`property int a: a + 1`,
    // `opacity: opacity * 0.5`, `Sub { u: u + 1 }`): a cycle of one, reported
    // with the others (resolve_reads() finds it, build_graph() says so).
    bool self_read = false;
    bool derived   = false;   // has a binding that must be recomputed
    bool geometry  = false;   // writing it invalidates the layout
    bool source    = false;   // an element property with no binding, written by a handler
    bool breakable = false;   // an element binding a handler can replace
    bool is_global = false;   // one global property, as this component sees it
    bool is_keyed  = false;   // F4: one keyed native global function call,
                              // as this component made it -- global/keyed_func the
                              // function, keyed_key_expr the argument it passed for
                              // reads(key ...)
    const GlobalDecl* keyed_global   = nullptr;
    const FuncDecl*   keyed_func     = nullptr;
    const Expr*       keyed_key_expr = nullptr;
    bool is_language = false; // the active language, read by a dTr()/dTranslate()
    bool is_platform = false; // one platform fact -- Screen.width, Application.state,
                              // Clipboard.text -- as this component sees it
    int  platform_prop = -1;  // is_platform: the row of dilc's kPlatform table
    bool is_bind   = false;   // a `Binding` element: elem is the Binding
    bool is_count  = false;   // a repeated block's count: elem is the block
    bool is_index  = false;   // a repeated block's loop variable, one per instance
    bool is_state_set = false;   // the state a handler last assigned
    bool is_motion    = false;   // a positioner's transitions moving its children: elem
    bool is_row       = false;   // a copy's row, or one field of it (row_field, -1 for
                                 // the whole row): elem is the block
    int  row_field    = -1;
    bool is_block_prop = false;  // a property of the element a block makes: elem is that
                                 // element, prop the declaration
    bool is_model_rev = false;   // a model's contents, as a revision: prop (a model<T>
                                 // property, polled) or elem (a ListModel, written here)
    bool is_created   = false;   // what was created into a container, elem: polled
    char sf_what      = 0;       // a SortFilterModel's (elem) 'm' source, 's' sort, 'f' filter;
                                 // a DelegateModel's 'm' source, 'g' filterOnGroup, 'r' groups (polled)
    int  state_ov     = -1;      // a property states change: index into Info::overrides
    int  machine      = -1;      // is_state_set: which state machine
    std::string name;            // is_state_set: the machine's member prefix; a component
                                 // property's override: the property's name
    int  anchor_ov    = -1;      // the anchors states change: index into Info::anchor_ovs
    int  parent_ov    = -1;      // the parent states change: index into Info::parent_ovs

    PropDecl*   prop   = nullptr;   // is_prop
    Element*    elem   = nullptr;   // element binding, or the ScrollView of is_scroll
    Assignment* assign = nullptr;
    GlobalDecl* global = nullptr;   // is_global
    const PropSpec* poll_spec = nullptr;   // is_poll: which of the element's it reads
    const PropDecl* poll_prop = nullptr;   // ...or which of an instance's properties

    // `on<Prop>Changed` written on an instance: the handlers this poll
    // runs once it has seen the value move, in the order they were written.
    std::vector<int> changed_handlers;
    int         global_prop = -1;   // which of its properties

    std::vector<int>     deps;        // slots read directly
    std::vector<GeoRead> geo_reads;   // layout results read
    std::vector<int>     geo_deps;    // the geometry slots behind those results
    int                  level = 0;   // layout passes that must run before evaluating it

    // Reads whose slots may not exist yet while checking; resolved into deps
    // once every binding has one.
    std::vector<std::pair<const Element*, std::string>> prop_reads;
    std::vector<const Element*>                             implicit_reads;
    std::vector<const Element*>                             enabled_reads;
    std::vector<const Element*>                             shown_reads;
    std::vector<std::pair<const Element*, const PropSpec*>> poll_reads;
    std::vector<const Element*>                             created_reads;
    struct ThroughRead
    {
        std::string key;    // what the base is, for sharing one poll
        const Expr* base = nullptr;
        char        what = 0;
        bool        window = false;
        std::string getter;   // what 'N'
        Type        type;
    };
    std::vector<ThroughRead> through_reads;
};

// One property something animates: an element's, or the component's own. It
// has its own `animate`, is named by a state's `in` or `out`, or both.
struct AnimInfo
{
    Element*           elem = nullptr;
    const PropSpec*    spec = nullptr;
    PropDecl*          prop = nullptr;
    const AnimateDecl* own  = nullptr;
    std::vector<std::pair<const StateDecl*, const AnimateDecl*>> ins;
    std::vector<std::pair<const StateDecl*, const AnimateDecl*>> outs;
    int                ov   = -1;   // the state override that writes it, if one does
    std::string        var;         // its C++ member

    // A Behavior whose animation tree moves it, rather than a curve: the
    // member is then a dil::AnimTree.
    Element*           behavior = nullptr;

    // An instance's declared property a state changes, moved by a transition.
    const PropDecl*    inst  = nullptr;

    // Moved by transitions: which of Info::trans hold it.
    std::vector<int>   held_by;
};

// Every value the states give one element property, and what it goes back to
// when none of them is active: the element's own binding, recomputed, or the
// value it had when the component was built.
//
// The property is an element's (elem, spec), an instance's declared property
// (elem, inst) or the component's own (prop).
struct StateOverride
{
    Element*        elem = nullptr;
    const PropSpec* spec = nullptr;
    PropDecl*       prop = nullptr;
    const PropDecl* inst = nullptr;
    int             machine = 0;
    std::vector<std::pair<const StateDecl*, const StateChange*>> values;
    int             slot       = -1;
    int             anim       = -1;
    int             own_slot   = -1;      // the element's own binding, if it has one
    bool            rest_bound = false;   // go back by recomputing that binding
    std::string     rest_var;             // ...or to this, captured at construction

    bool            snapshot   = false;   // some state's value is worked out once, on entry
    bool            leave_keep = false;   // some state's value outlives it (restoreEntryValues: false)
    bool            deferred   = false;   // a transition's PropertyAction lets its value go
};

// The anchors states give one element: each state's seven edges, and the base
// ones -- Element::anchor -- for the rest.
struct AnchorOverride
{
    Element* elem    = nullptr;
    int      machine = 0;
    std::vector<std::pair<const StateDecl*, std::vector<Element::AnchorEdge>>> sets;
    int      slot    = -1;
};

// The parent states give one element.
struct ParentOverride
{
    Element* elem    = nullptr;
    int      machine = 0;
    std::vector<std::pair<const StateDecl*, Element*>> parents;
    int      slot    = -1;

    // The transitions (by their place in the machine's) with a ParentAnimation
    // that takes the element through its `via`, and that ParentAnimation.
    std::vector<std::pair<int, const Element*>> routes;
};

// One set of states: a component's own, or a StateGroup's. `state` is a
// component property -- `state`, or `<id>_state` for a group -- whose type is
// the machine's enum.
struct StateMachine
{
    Element*              owner = nullptr;
    std::string           enum_name;
    std::string           prefix;      // the members: dil_state, dil_<id>_state
    int                   prop_index = -1;
    PropDecl*             prop       = nullptr;
    int                   set_slot   = -1;
    bool                  track      = false;   // keeps where it came from and a serial
    bool                  scripts    = false;   // some state has a StateChangeScript
    std::vector<Element*> transitions;           // Transition elements
    std::vector<int>      trans;                 // ...as Info::trans indices
    std::vector<std::string> initial;            // `state: "open"` on the owner
};

// One Transition: which changes it answers, and what it moves.
struct TransInfo
{
    Element*                 elem    = nullptr;
    int                      machine = 0;
    std::vector<int>         from, to;           // state values; with `from_any` / `to_any` for "*"
    bool                     from_any = false, to_any = false;
    std::vector<int>         held;               // overrides whose followers it moves
    std::vector<int>         deferred;           // overrides whose values it lets go
    std::vector<std::string> scripts;            // StateChangeScripts it runs itself
};

// `x.sig.connect(f)`: a signal delivered to a function of this component, or
// forwarded to a signal of its own or a global's. One per what it joins; its
// trampoline (dil_conn<i>_) is declared on this component.
struct Connection
{
    enum Sender
    {
        ViaHandle,    // a handle, as created
        ViaSelf,      // the component itself: `picked`, `root.picked`
        ViaElement,   // an instance written in the file, by its id
        ViaGlobal,    // a global's signal
    };
    Sender            sender = ViaHandle;
    const Component*  from   = nullptr;   // the sending component (not for a global)
    const Element*    elem   = nullptr;   // ViaElement: which
    const GlobalDecl* global = nullptr;   // ViaGlobal: whose
    int               signal = -1;
    const FuncDecl*   fn     = nullptr;   // what it calls; null when it forwards
    bool              with_sender = false;   // fn takes the sender's handle first
    int               fwd_own     = -1;      // forwards: emits this component's signal number
    const GlobalDecl* fwd_global  = nullptr; // ... or this global's
    int               fwd_global_sig = -1;

    bool same(const Connection& o) const
    {
        return sender == o.sender && from == o.from && elem == o.elem && global == o.global &&
               signal == o.signal && fn == o.fn && with_sender == o.with_sender && fwd_own == o.fwd_own &&
               fwd_global == o.fwd_global && fwd_global_sig == o.fwd_global_sig;
    }
};

struct Info
{
    Component*            comp = nullptr;
    std::vector<Element*> elements;   // flattened, parents before children
    // The elements by each id they answer to (Element::has_id), in the order
    // of `elements`: sema's find_id() looks a name up here rather than through
    // every element. Made again when the elements, or any id, have changed
    // since (by_id_size, by_id_gen).
    mutable std::unordered_map<std::string, std::vector<Element*>> by_id;
    mutable size_t   by_id_size = (size_t)-1;
    mutable unsigned by_id_gen  = 0;
    // ...and the blocks by their id (find_block()), likewise.
    mutable std::unordered_map<std::string, Element*> block_by_id;
    mutable size_t   block_by_id_size = (size_t)-1;
    mutable unsigned block_by_id_gen  = 0;
    std::vector<Element*> repeats;    // the `for` blocks, which are not elements
    std::vector<Slot>     slots;
    std::vector<int>      order;      // topological: dependencies first

    // masks[i] is the transitive set of slots invalidated by writing slot i,
    // including i itself. One word array per slot, `words` words each.
    std::vector<std::vector<uint64_t>> masks;
    std::vector<uint64_t>              layout_mask;

    // The slots that read resolved geometry. Nothing in the graph can tell them
    // that a picture decoded on a worker has just made an item a different
    // size, so when one lands they are all marked dirty at once. See
    // dil::content_revision().
    std::vector<uint64_t>              geom_read_mask;

    // An element whose implicit size a slot reads, and which holds an instance
    // or the copies of a block. Those are classes of their own, flushed after
    // the one the slot is in at every level, so the slot may have measured
    // them before they had the sizes of this update: a `for` row whose height
    // is due, an `if` row just made. The generated code keeps what each such
    // read last saw and, once the classes inside have flushed, measures again
    // and marks the readers when it differs (dilc review 2026-11-11: `property
    // int total: column.height` stayed one change behind its rows for good).
    struct MeasureWatch
    {
        const Element*   elem = nullptr;
        std::vector<int> readers;
    };
    std::vector<MeasureWatch>          measure_watch;

    // The slots that write what Accessible.name or Accessible.description
    // says: left unwritten while no screen reader runs, and marked dirty
    // together when one starts. See dil::a11y::names_wanted().
    std::vector<uint64_t>              a11y_name_mask;
    bool                               any_a11y_name = false;

    // level_masks[n]: the slots evaluated once n layout passes have run.
    std::vector<std::vector<uint64_t>> level_masks;

    // Functions passed to Dil.callLater(), in the order they were first seen: one
    // bit each in the component's pending mask.
    std::vector<const FuncDecl*> later;

    int words       = 1;
    int passes      = 1;   // layout passes an update may need
    int bounds_slot = 1;

    std::vector<AnimInfo>       anims;
    std::vector<StateOverride>  overrides;
    std::vector<AnchorOverride> anchor_ovs;
    std::vector<ParentOverride> parent_ovs;
    std::vector<StateMachine>   machines;
    std::vector<TransInfo>      trans;
    std::vector<Connection>     connections;   // what connect() names, each once
    PropDecl*                   state_prop     = nullptr;   // the component's own `state`, with states
    int                         state_set_slot = -1;
    bool                        transitions    = false;     // some DIL state has in or out

    // The slots made on a first read -- global_slot(), platform_slot(),
    // language_slot(), a keyless keyed_slot() -- by what they stand for, so a
    // read finds its slot without walking every slot (dilc review 2026-10-19).
    std::map<std::pair<const void*, int>, int>         global_slots;
    std::map<std::pair<const void*, const void*>, int> keyed_slots;
    std::map<int, int>                                 platform_slots;
    int                                                language_slot = -1;
};

struct SemaOptions
{
    int max_layout_passes = 3;   // needing more is a compile error

    // Every control the chosen style ships, by the name a .dil writes. Only
    // what a misspelled element is measured against: a control is loaded when
    // it is used, so one that is not used is otherwise never seen.
    std::vector<std::string> control_names;

    // The .req files this screen is compiled against, from `--requests`. Null,
    // or empty, means a `Request` element has nothing to name.
    const ReqCatalog* requests = nullptr;

    // The .qry files this screen is compiled against, from `--queries`. Null, or
    // empty, means a `Query` element has nothing to name.
    const QryCatalog* queries = nullptr;

    // `--regex`: the app is built with the REGEX keyword, so RegExp() may take
    // a pattern made while running and the device carries the parser for it.
    bool regex_runtime = false;

    // `--argb-colors`: a colour string with an alpha digit pair is alpha first --
    // "#aarrggbb" and "#argb" -- rather than CSS's "#rrggbbaa" and "#rgba".
    // For a ported app (dil_android_app(... COLORS argb)); dilc sets
    // it for the app's own files only, never for the controls DIL ships.
    bool argb_colors = false;

    // Whether this file may declare names that start with dil_ -- what dilc
    // calls the members and locals it makes. The controls DIL ships do, being
    // DIL's own code; an app's files may not, so that nothing an app declares
    // can meet a name dilc chose.
    bool dil_names = false;

    // `--hlsl-fxc <fxc.exe>`: the app is built for Windows, where a ShaderEffect
    // runs as HLSL. Its GLSL is translated (and refused, naming the construct,
    // when it leaves the documented subset) and fxc compiles the result, so the
    // generated code carries the bytecode.
    bool        hlsl = false;
    std::string hlsl_fxc;

    // `--hlsl-dump <dir>`: also write the complete HLSL of each ShaderEffect to
    // <dir>/hlsl<N>.hlsl (N counts from 0 in the order they are met). With no
    // --hlsl-fxc the shader is checked and dumped, not compiled. What
    // tools/linux/hlsl-identity.sh compares.
    std::string hlsl_dump;

    // `--spirv <dir>`: the same for Vulkan -- each ShaderEffect's GLSL is
    // checked against the subset and written as SPIR-V to <dir>/shader<N>.spv.
    std::string spirv_dir;

    // `--spirv-embed`: a Linux build -- each ShaderEffect's SPIR-V is kept on the assignment, and the generated code
    // registers it under the GLSL it stands for (dil::register_effect_spirv), as the Windows build does the HLSL.
    bool spirv_embed = false;

    // `--msl <dir>` and `--msl-embed`: the same for Metal (a macOS build) -- each ShaderEffect's MSL written to
    // <dir>/shader<N>.metal, or kept on the assignment and registered by the generated code under its GLSL
    // (dil::register_effect_msl).
    std::string msl_dir;
    bool        msl_embed = false;

    // `--dump-stage <pass>` (with --dump-load): run() does the passes up to
    // and including this one and none after, so rdil's differential tool can
    // compare the File each lowering leaves (rdil's DECISIONS.md D14). Empty:
    // every pass, as always.
    std::string stop_after;
};

// The names --dump-stage takes, in the order run() does them; false for any other.
bool sema_stage_known(const std::string& name);

// --dump-sema: which of sema's value types (point, size, ...) s is, or -1.
int builtin_struct_index(const StructDecl* s);

// Runs every check and fills `out`. Returns false if anything was reported.
bool analyze(File& f, Diags& d, const SemaOptions& opt, std::vector<Info>& out);

// "Rectangle" -> "dil::Rectangle", and so on. Null for an unknown element.
// A `native element` answers with the app's own class.
const char* runtime_class(const std::string& kind);

// An element kind's property by name (null: it takes none such), and
// every property it takes -- what `dilc --dyn-primitives` writes setters for.
const PropSpec*          element_spec(const std::string& kind, const std::string& name);
std::vector<std::string> element_prop_names(const std::string& kind);

// A `native element`, as sema registered it from the file and its imports:
// what the rest of dilc asks of an element of that kind. Each property is a
// Sink::Accessor -- set_<name>(v) to write it, <name>() read back polled.
struct NativeKind
{
    const NativeElementDecl* decl = nullptr;
    std::string              base_cls;   // the class dilc writes: <Name>Base
    std::vector<PropSpec>    props;      // one per declared property, in order
    // A native object: its declaration, then those of the native objects it
    // derives from, nearest first -- whose members it has too.
    std::vector<const NativeElementDecl*> chain;
};
// Null when `kind` is not one.
const NativeKind* native_kind(const std::string& kind);

// The table runtime_class() reads, so that a .dil naming an element DIL has
// never heard of can be told which one it probably meant.
struct ElementKind
{
    const char* name;
    const char* cls;
};
const ElementKind* element_kinds(int& count);

// Forgets the `native element`s a run registered. They point into the File that run analyzed, so a program
// that analyzes more than one File (the converter's gate does, dilc does not) calls this before it loads the next:
// load_file() asks runtime_class() about a base before analyze() has cleared the table itself.
void reset_native_registry();

// `dilc --dump-schema`: "Kind property" per line for every element kind.
void dump_schema(std::ostream& out);

// Whether `child` was written inside an instance and lands in the instance's
// default container (its contentItem), which is then what `parent` means
// for it -- rather than being handed to a slot.
bool is_content_child(const Element& child);

// Whether an element of this kind holds children.
bool holds_children(const std::string& kind);

// Whether the slot is an element's own Accessible.name or .description
// binding: a plain field write that dilc leaves out while no screen reader
// runs (Info::a11y_name_mask).
bool is_a11y_name_slot(const Slot& s);

// An `if / else if` chain of three or more (Element::if_chain): the branch
// before `rep`, null for the first; and every branch, given the first.
const Element*              chain_prev(const Element& rep);
std::vector<const Element*> chain_of(const Element& first);

// A Flickable, or a view built on one.
bool is_flick_kind(const std::string& kind);

// ListView or GridView.
bool is_view_kind(const std::string& kind);
bool is_delegate_view_kind(const std::string& kind);   // and PathView, and tables
bool is_table_kind(const std::string& kind);           // TableView and its headers

// Accepts #rgb, #rgba, #rrggbb and #rrggbbaa, producing 0xAABBGGRR -- the
// order a vertex colour wants.
// `css`: read it CSS's way whatever --argb-colors says (Expr::css_color).
bool parse_color(const std::string& s, unsigned& out, bool css = false);

// A CSS or SVG colour name, or `transparent`, as colour strings: the same
// 0xAABBGGRR. Only where a colour is wanted -- a column of strings that happen
// to be names ("red", "tan") is not a column of colours.
bool parse_color_name(const std::string& s, unsigned& out);

} // namespace dilc
