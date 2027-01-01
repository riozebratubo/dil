// DIL compiler: source locations, diagnostics, types, and the AST.
//
// Host-side code. Unlike the runtime this is built with the full standard
// library and exceptions enabled -- it runs on your desktop and ships nothing.
#pragma once

#include <stdint.h>

#include <deque>
#include <map>
#include <memory>
#include <string>

#include "dil/runtime/dil_rich.h"
#include <vector>

namespace dilc {

struct Component;
struct Element;
struct SvgIcon;   // dil_svg.h
struct FieldDecl;
struct FuncDecl;
struct GlobalDecl;
struct PropDecl;
struct PropSpec;
struct SlotDecl;

//-----------------------------------------------------------------------------
// Source locations and diagnostics
//-----------------------------------------------------------------------------

struct Loc
{
    int line = 0;
    int col  = 0;
    // Which file the line and column count in: 0 is the file being compiled,
    // anything else an id loc_file_name() answers. The loader stamps an
    // imported file's tokens with one, so an error found later -- sema runs
    // on the merged File under the compiled file's Diags -- still names the
    // file it is in (dilc review pass 2, 2026-10-18).
    int file = 0;
};

struct Diag
{
    Loc         loc;
    std::string msg;
};

// The files Loc::file names, process-wide: ids start at 1 and are never
// reused, so a loc outlives the run that stamped it.
inline std::vector<std::string>& loc_files()
{
    static std::vector<std::string> files;
    return files;
}

inline int register_loc_file(const std::string& file)
{
    std::vector<std::string>& files = loc_files();
    for (size_t i = 0; i < files.size(); ++i)
        if (files[i] == file)
            return (int)i + 1;
    files.push_back(file);
    return (int)files.size();
}

// Null when the id is 0 or unknown: the diagnostic belongs to the Diags' own file.
inline const char* loc_file_name(int id)
{
    const std::vector<std::string>& files = loc_files();
    return id >= 1 && id <= (int)files.size() ? files[(size_t)id - 1].c_str() : nullptr;
}

class Diags
{
public:
    explicit Diags(std::string file) : file_(std::move(file)) {}

    // The same message at the same place once: a base declared in the file
    // it is used in is checked once per component based on it, and its
    // error was said that many times (dilc review 2026-10-19).
    void error(Loc loc, std::string msg)
    {
        for (const Diag& d : items_)
            if (d.loc.line == loc.line && d.loc.col == loc.col && d.loc.file == loc.file && d.msg == msg)
                return;
        items_.push_back({ loc, std::move(msg) });
    }

    // Something the build goes on with, but a person should hear about: a value
    // the .dil wrote that DIL is going to ignore. Muted while an imported
    // component is checked, since its own file's run already said it.
    void warn(Loc loc, std::string msg)
    {
        if (!muted_)
            warnings_.push_back({ loc, std::move(msg) });
    }
    void mute(bool m) { muted_ = m; }

    const std::vector<Diag>& warnings() const { return warnings_; }

    bool        failed() const { return !items_.empty(); }
    const char* file()   const { return file_.c_str(); }

    const std::vector<Diag>& items() const { return items_; }

private:
    std::string       file_;
    std::vector<Diag> items_;
    std::vector<Diag> warnings_;
    bool              muted_ = false;
};

//-----------------------------------------------------------------------------
// Types
//-----------------------------------------------------------------------------

enum class TypeKind
{
    Unknown,
    Void,     // what a function without `-> type`, or a callback, returns
    Int,
    Real,
    Bool,
    String,
    Color,
    Named,    // a name the parser cannot place; sema makes it an Enum or a Struct
    Enum,
    Struct,   // a `struct`, or a value type: point, size, rect, font, image
    List,
    Map,      // map<K, V>: key is K, elem is V
    Model,    // model<T>: rows a repeated block or a view is made from; elem is T
    Table,    // table<T>: rows and columns of T a TableView shows; elem is T
    Tree,     // tree<T>: nodes of T a TreeView shows; elem is T
    Handle,   // an instance created while running, named by its type: `Card`, or
              // `Item` for any; comp is the component, null for Item
    Element,  // an element of the screen, named by its id -- `stack.push(detail)`.
              // Worked out where the C++ is written, so it is one pointer and no lookup.
    Native,   // a C++ object the app owns, declared `native type X class "ns::X"`:
              // carried as a non-owning ns::X*, null until given, compared by identity.
};

struct EnumDecl;
struct StructDecl;
struct NativeTypeDecl;
struct ReqBlock;
struct ReqField;
struct ReqCatalogEntry;
struct QryCatalogEntry;
struct QryProp;

// A DIL type. A primitive is its kind alone. An enum or a struct is named and,
// once sema has resolved it, points at its declaration; a list has its element.
struct Type
{
    TypeKind                    kind = TypeKind::Unknown;
    std::string                 name;             // Named, Enum, Struct
    std::shared_ptr<const Type> elem;             // List, Model; Map's value
    std::shared_ptr<const Type> key;              // Map's key only
    const EnumDecl*             en   = nullptr;   // Enum, once resolved
    const StructDecl*           st   = nullptr;   // Struct, once resolved
    const Component*            comp = nullptr;   // Handle: the component; null for Item
    const ::dilc::Element*              tmpl  = nullptr;  // Handle: an inline Component's block, instead
    const Component*            owner = nullptr;  // ...and the component it is written in
    const NativeTypeDecl*       nt    = nullptr;  // Native, once resolved

    Type() = default;
    Type(TypeKind k) : kind(k) {}   // implicit: a kind on its own is a primitive type

    static const Type Unknown, Void, Int, Real, Bool, String, Color, Element;

    static Type named(const std::string& n);
    static Type list_of(const Type& element);
    static Type map_of(const Type& key, const Type& value);
    static Type model_of(const Type& row);
    static Type table_of(const Type& cell);
    static Type tree_of(const Type& node);
};

bool operator==(const Type& a, const Type& b);
bool operator!=(const Type& a, const Type& b);

std::string type_name(const Type& t);
bool        type_is_number(const Type& t);
bool        type_is_heavy(const Type& t);   // string, struct or list: C++ takes it by const&

// A unit suffix on a number literal. `None` means a bare number, which is
// treated as dp wherever a length is expected and as a plain number elsewhere.
enum class Unit
{
    None,
    Dp,
    Px,
    // Scale-independent, Android's own `sp`. 16sp is 16dp times the
    // system font-size setting (dil::screen::font_scale()), so text honours
    // it while a dp-exact layout around the text does not move.
    Sp,
    Percent,
    Ms,    // a duration, 200ms: only an animation's `duration` takes one
    Sec,   // 0.3s
};

//-----------------------------------------------------------------------------
// Expressions
//-----------------------------------------------------------------------------

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

// One piece of an interpolated string: either a literal run or an embedded
// expression from a `{...}` hole.
struct InterpPart
{
    bool        is_expr = false;
    std::string literal;
    ExprPtr     expr;
};

enum class ExprKind
{
    Number,
    StringLit,
    BoolLit,
    Ident,
    Member,     // a[0] . text
    Call,       // text ( a... )
    Unary,      // op a[0]
    Binary,     // a[0] op a[1]
    Ternary,    // a[0] ? a[1] : a[2]
    Interp,     // parts
    StructLit,  // Pair { a: 1 }: text is the type, fields the names, a the values
    ListLit,    // [ a... ]
    Index,      // a[0] [ a[1] ]
    Stmts,      // a binding written as a block, `{ if (x) return 1; return 2 }`: block
};

struct Body;

// What an Ident or Member turned out to name, decided by sema.
enum class Ref
{
    None,
    Prop,       // a component property; prop_index says which
    Param,      // a parameter of the enclosing function
    Keyword,    // `content` or `fill`, only valid as a width:/height: value
    ElemProp,   // an element's declared property: ref_elem, ref_spec
    Geom,       // an element's resolved rect in dp: ref_elem, ref_what 'x' 'y' 'w' 'h'
    ParentGeom, // what holds a component's root while it runs: ref_elem the root,
                // ref_what 'w' 'h' its size in dp, 'p' whether there is one
    Implicit,   // an element's unconstrained content size: ref_elem, ref_what 'w' 'h'
    BoundSize,  // the value an element's own width/height binding gave it, in dp:
                // ref_elem, ref_what 'w' 'h'
    Scroll,     // a ScrollView's offset ('o') or content size ('w' 'h'): ref_elem
    Enabled,    // an element's `enabled` as it reads, polled: ref_elem
    Shown,      // ...and its `visible`, which is inherited the same way
    Poll,       // what a pointer handler reports, polled: ref_elem, ref_spec
    ElemRef,    // an element as a value, `element`: ref_elem is the element
    Through,    // a member through an element value, a[0]: ref_what says which (dil_window.h),
                // through_window when a[0] is a Window
    Local,      // a `let` or `for` variable: local
    Field,      // a struct's field: a[0] is the struct, field says which
    Length,     // a list's length: a[0] is the list
    EnumValue,  // Direction.Up: type.en and text say which
    Builtin,    // a builtin read rather than called: Math.PI, s.length
    Global,     // a global's property: global_index, prop_index
    Platform,   // Screen.width, Application.state, Clipboard.text: prop_index is
                // the row of dilc's own kPlatform table
    RepeatVar,  // the loop variable of a repeated block: ref_elem is the block
    StateSet,   // the state a handler last assigned; only in the `state` sema builds
    ViewTransition,   // ViewTransition.index ('i'), .destination ('d'), .targetIndexes ('t'):
                      // ref_what; only inside a positioner's transition

    ModelRow,   // a repeated block's row: `c` in `for c[i] in m`, modelData, model.x's
                // base: ref_elem is the block
    ModelElem,  // a ListModel named by its id, as a value: ref_elem is the ListModel
    ModelCount, // how many rows: of a model value (a[0]), a ListModel (ref_elem, with
                // no a), or a Repeater (ref_elem is the block, ref_what 'r')
    BlockProp,  // a property declared on the element a block makes: ref_elem is that
                // element, prop_index which of its block_props

    Handle,     // through a handle, a[0]: ref_what 'v' valid, 'p' a property (handle_prop);
                // or 'l', a Loader's item: ref_elem is the Loader
    Created,    // what was created into a container, ref_elem: ref_what 'n' count,
                // 'c' children
    ViewCurrent, // ListView.isCurrentItem in a delegate: ref_elem is the view's block
    ViewDelay,   // ListView.delayRemove in a delegate: ref_elem the view's block
    ViewSection, // ListView.section / previousSection / nextSection: ref_elem the view's block,
                 // ref_what 'c' 'p' 'n'. A section delegate's `section` is its own property.

    DelegateGroup, // DelegateModel.in<Group> ('i') or <group>Index ('x') in a delegate:
                   // ref_elem the block, group_bit the group
    PathPlace,     // PathView.<attribute> ('a', group_bit which) or PathView.onPath ('o') in a
                   // delegate: ref_elem the view's block
    TableCell,     // row ('r'), column ('c') or display ('d') in a table's delegate: ref_elem
                   // the block

    ReqResult,     // `result.<member>` in a Request's handler: ref_elem is the Request,
                   // text the member of its Result
    QryResult,     // `result.<member>` in a Query's handler: ref_elem is the Query,
                   // text what is read (`value`, `found`, `exists`, or a member of the row)
    Inner,         // a TestCase reading inside an instance it holds, `c.inc.text`:
                   // ref_elem the instance, inner_cxx the C++ after it
};

// What a Call names, decided by sema.
enum class Callee
{
    None,
    Function,   // a component function: func
    Callback,   // a callback, emitted; only ever a statement
    Builtin,    // one of the compiled builtins below: builtin says which
    ListMethod, // append, removeAt or clear, on object; only ever a statement
    ElementMethod, // an element's own: a Timer's start, stop or restart
    ModelMethod,   // a model's: a ListModel's append ... clear, and get(i) on any model;
                   // object is the model
    Create,        // Card.create(container, { ... }, index): ref_elem is the container,
                   // type the handle
    HandleMethod,  // on a handle, object: ref_what 'd' destroy(), 'f' a function (func)
    InstanceMethod, // a function of a component held here: ref_elem, func; only ever
                    // called by a statement
    Connect,       // `h.sig.connect(fn)`: object is `h.sig`, ref_what 'c' connect, 'x'
                   // disconnect, func the receiving function, prop_index the
                   // connection (Info::connections), qual the receiving component
    GlobalFunction, // a global's own function: global, func
    GlobalSignal,   // a global's signal, emitted: global, and text its name; only
                    // ever from a handler or a function
    NativeMethod,   // a `native object`'s function through a pointer to it: object
                    // is the pointer, func the declaration; nothing when it is null
};

// DIL's builtin library: Math, String, Number and Dil functions, each
// compiled to C++ rather than dispatched. Most become one expression; the rest
// call dil/runtime/dil_builtins.h, which is its own translation unit so an app
// that uses none of them links none of it.
enum class Builtin
{
    None,
    // Math
    Min, Max, Abs, Floor, Ceil, Round, Trunc, Sqrt, Pow, Sin, Cos, Atan2, Log, Exp, PI,
    Infinity, NaN,   // JavaScript's globals
    // the rest of JavaScript's Math (dilc review 2026-10-19)
    Tan, Asin, Acos, Atan, Log2, Log10, Sign, Hypot, Cbrt, Random,
    // string
    Length, ToUpperCase, ToLowerCase, Trim, StartsWith, EndsWith, Includes, Slice, Arg,
    IsEmpty, CharacterCount, TrimStart, TrimEnd, Substring, CharAt, At, CodePointAt,
    IndexOf, LastIndexOf, Split, Replace, ReplaceAll, PadStart, PadEnd, Repeat,
    ToFloat, IsFloat, ToInt, IsInt, EqualsIgnoreCase, CompareIgnoreCase, LocaleCompare,
    Match, Search,
    // JavaScript's parseInt(s, radix) and parseFloat(s) of a string: the number
    // it starts with (DIL review 2026-10-24); toInt/toFloat read the whole string
    ParseInt, ParseFloat,
    // Normalize(form) and the language's case mappings
    Normalize, ToLocaleUpperCase, ToLocaleLowerCase,
    // a list of values' join(sep)
    Join,
    // a list of values' indexOf(v) and includes(v)
    ListIndexOf, ListIncludes,
    // a map<K,V>'s own: contains(k) and keys()
    MapContains, MapKeys,
    // String.fromCodePoint, encodeURIComponent, decodeURIComponent, Dil.btoa, Dil.atob
    FromCodePoint, EncodeUriComponent, DecodeUriComponent, Btoa, Atob, ListConcat, ConsoleLog, StandardLocations,
    // regular expressions: RegExp(pattern, flags), re.test(s), re.exec(s), s.matchAll(re),
    // a match's group(name), and the members
    RegExp, RegexTest, RegexValid, RegexError, RegexSource, RegexFlags, RegexExec, MatchAll, RegexGroup,
    // number
    ToFixed, ToLocaleString, NumberToString,
    // Dil
    Rgba, Hsla, Darker, Lighter, Tint, Alpha, MakePoint, MakeSize, MakeRect, MakeVector2D, MakeVector3D, MakeVector4D, MakeMatrix4x4, CallLater,
    Hsva, ColorEqual, FormatDateTime,   // dilc review 2026-10-19
    Oklch, OklchL, OklchC, OklchH, Luminance, Contrasting,
    // Dil: the platform
    OpenUrlExternally,
    // Clipboard
    ClipboardSetText,
    // ...beyond text (dil_clipboard_rich.cpp)
    ClipboardSetImage, ClipboardSaveImage, ClipboardSetFiles,
    // HTML and any MIME type
    ClipboardSetHtml, ClipboardSetData, ClipboardHasFormat, ClipboardData,
    // Platform: immersive fullscreen and keep-awake
    PlatformSetFullScreen, PlatformSetKeepAwake, PlatformSetEdgeToEdge, PlatformSetHideNavigationBar, PlatformSetTopGapColor, PlatformVibrate,
    // Platform: runtime permissions (dil_screen.h)
    PlatformHasPermission, PlatformRequestPermission,
    // Toast.show(text, duration): Android's toast, queued (dil/runtime/dil_toast.h)
    ToastShow,
    // SystemToast.show(text, duration): android.widget.Toast itself (dil/notify/dil_notify.h)
    SystemToastShow,
    // Notification.*: system notifications (dil/notify/dil_notify.h)
    NotificationShow, NotificationSchedule, NotificationScheduleIn, NotificationCancel,
    NotificationCancelAll, NotificationRequestPermission,
    // Work.*: background work and downloads (dil/work/dil_work.h)
    WorkSchedule, WorkSchedulePeriodic, WorkCancel, WorkDownload, WorkSystemDownload, WorkCancelDownload,
    // Dil.taskbarProgress.*: the taskbar button's / Dock icon's progress bar
    // (dil/taskbar/dil_taskbar_progress.h, dil_app TASKBAR_PROGRESS)
    TaskbarAvailable, TaskbarStart, TaskbarSet, TaskbarPause, TaskbarError, TaskbarEnd,
    // Material: the palette and the shading of a custom colour
    MaterialColor, MaterialShade,
    MaterialShadowOffset, MaterialShadowBlur, MaterialShadowSpread,
    // color.r, .g, .b, .a
    ColorR, ColorG, ColorB, ColorA,
    // a list of structs as the list of one field's text: ComboBox's textRole and valueRole
    Project,
    // date: Date.now/ymd/monthName/dayName/firstDayOfWeek, Dil.formatDate, Calendar.*
    DateNow, DateYmd, DateMonthName, DateDayName, DateFirstDay, FormatDate, FormatTime, LocaleTimeFormat,
    // Dil.locale(name), a Locale carried as its name: its properties, in
    // dil::i18n::LocaleField's order (dil_emit.cpp counts on it), its name,
    // and its month and day names.
    MakeLocale,
    LocaleDecimalPoint, LocaleGroupSeparator, LocalePercent, LocaleZeroDigit, LocaleExponential,
    LocaleAmText, LocalePmText, LocaleFirstDayOfWeek, LocaleTextDirection, LocaleNameOf,
    LocaleMonthName, LocaleStandaloneMonthName, LocaleDayName, LocaleStandaloneDayName,
    LocaleFromString,
    CalendarDays, CalendarWeekdays,
    // a date's own functions: d.getFullYear() ... d.sameDay(o)
    DateYear, DateMonth, DateDay, DateWeekday, DateHours, DateMinutes, DateSeconds, DateMillis,
    DateIsValid, DateStartOfDay, DateAddDays, DateAddMonths, DateDaysTo, DateSameDay,
    // Date.today/fromString/fromMSecsSinceEpoch/... and the calendar's facts
    DateToday, DateFromString, DateFromMs, DateFromSecs, DateInvalid, DateLeapYearOf, DateDaysInMonthOf,
    DateDaysInYearOf, DateWeeksInYearOf, DateLocalZone, DateZones, DateFormatDuration, DateFormatRelative,
    // a date's own: instants and zones
    DateGetTime, DateTzOffset, DateUtcOffset, DateIsDst, DateZoneId, DateToZone, DateWithZone, DateToUtc,
    DateToLocal, DateToIsoString,
    // ...its calendar
    DateDayOfYear, DateWeekNumber, DateWeekYear, DateDaysInMonth, DateIsLeapYear,
    // ...and moving it
    DateAddYears, DateAddHours, DateAddMinutes, DateAddSecs, DateAddMSecs, DateWithYear, DateWithMonth,
    DateWithDate, DateWithTime, DateEndOfDay, DateStartOfWeek, DateEndOfWeek, DateStartOfMonth, DateEndOfMonth,
    DateStartOfYear, DateEndOfYear, DateMonthsTo, DateYearsTo, DateSecsTo, DateMSecsTo, DateToRelative,
    // free
    DTr, DTranslate,
    // TestCase built-ins: free functions, legal only inside a
    // function of a component whose base is TestCase. verify/compare/skip/
    // fail/expectFail map straight onto dil::test::detail::*, the same checks
    // DIL_VERIFY/DIL_COMPARE/... compile to; the Try* forms pump the frame
    // loop first; the rest are the harness's own actions (dil_test_case.h).
    TcVerify, TcCompare, TcSkip, TcFail, TcExpectFail,
    TcTryVerify, TcTryCompare, TcWait,
    TcTap, TcLongPress, TcDoubleTap, TcSwipe, TcKeyClick, TcType, TcBack,
    // FuzzyCompare/ignoreWarning, the test actions' names,
    // touchEvent(...) and the steps chained on it (TcTouchStep, the method
    // being the call's name), and a SignalSpy's reads (qual: the spy's id).
    TcFuzzyCompare, TcIgnoreWarning,
    TcMouseClick, TcMousePress, TcMouseRelease, TcMouseMove, TcMouseDoubleClick,
    TcMouseDrag, TcMouseWheel, TcKeyPress, TcKeyRelease, TcKeySequence,
    TcTouchEvent, TcTouchStep,
    TcSpyCount, TcSpyValid, TcSpyClear, TcSpyWait, TcSpyArg, TcSpyName,
    // Canvas (F2): getContext("2d"), free; the rest are a
    // CanvasContext's own -- ctx.beginPath() and so on.
    CanvasGetContext,
    CanvasReset, CanvasBeginPath, CanvasClosePath, CanvasMoveTo, CanvasLineTo,
    CanvasBezierCurveTo, CanvasStroke, CanvasFill,
    // The rest of Context2D, one id: the method is the call's
    // name, its parameters checked against a table in sema.
    CanvasMethod,
};

struct Expr
{
    ExprKind kind = ExprKind::Number;
    Loc      loc;

    double      num    = 0.0;
    Unit        unit   = Unit::None;
    bool        is_int = false;      // the literal was written without a '.'
    bool        bval   = false;
    std::string text;                // identifier, member name, call name, string body
    std::string qual;                // Call: `Math` in Math.floor(x), `root` in root.f(x)
    std::string op;

    std::vector<std::string> fields;   // StructLit: the field names, one per value in a
    ExprPtr                  object;   // Call on a value: xs in xs.append(1)

    std::vector<ExprPtr>    a;
    std::vector<InterpPart> parts;

    // Filled in by sema.
    Type            type          = Type::Unknown;
    Ref             ref           = Ref::None;
    int             prop_index    = -1;
    const Element*  ref_elem      = nullptr;
    const PropSpec* ref_spec      = nullptr;
    char            ref_what      = 0;
    // Ref::Geom through `parent` from a child of an instance whose component
    // has a default container: that container's rectangle (the contentItem),
    // not the instance's.
    bool            ref_content   = false;
    // Ref::Implicit read as `width`/`height` of an instance whose component's
    // root sizes itself (`height: col.height + 24`): that size, as a
    // property is, while the root holds it -- its implicit size otherwise.
    bool            ref_own_size  = false;
    bool            through_window = false;   // Ref::Through on a Window
    // Ref::Through with ref_what 'N': a native object's property read through
    // a pointer to it, by the getter its declaration names.
    std::string     through_getter;
    std::string     inner_cxx;               // Ref::Inner: `.inc().text()` and the like
    bool            coerced_color = false;   // a string literal accepted where a color was wanted
    // Written in one of the controls DIL ships: a colour string in it is CSS's
    // "#rrggbbaa" even where the app's own are "#aarrggbb" (--argb-colors),
    // which matters once a control's body is merged into an app's component.
    bool            css_color     = false;
    unsigned        color_val     = 0;       // the parsed 0xAABBGGRR, when coerced_color
    Callee          callee        = Callee::None;
    Builtin         builtin       = Builtin::None;   // Callee::Builtin, and Ref::Builtin
    const FuncDecl* func          = nullptr;   // Callee::Function
    int             local         = -1;        // Ref::Local
    const FieldDecl* field        = nullptr;   // Ref::Field
    const GlobalDecl* global      = nullptr;   // Ref::Global; prop_index says which property
    bool            coerced_image = false;     // a string literal accepted where an image was wanted
    const PropDecl* handle_prop   = nullptr;   // Ref::Handle 'p'
    int             group_bit     = -1;        // a DelegateModel group, Ref::DelegateGroup,
                                               // a group's count and methods
    unsigned        group_mask    = 0;         // the groups addGroups and the rest name
    int             regex         = -1;        // a compiled pattern: File::regexes' index

    // ExprKind::Stmts: the statements, and (filled in by sema, for the emitter)
    // the Info of the component it is checked in.
    std::shared_ptr<Body> block;
    const void*           block_info = nullptr;
    // ...a function written in a delegate, inlined at this call: statements
    // it may run for their effect, and a value only when it returns one.
    bool                  inline_fn  = false;
    // ...whose first `inline_params` statements are the lets that take the
    // arguments: checked with the caller's locals in scope.
    int                   inline_params = 0;
    // ...and the element the function is written on: its body is checked
    // there (its `index`, `height`, `parent` are that element's), while the
    // arguments are the caller's, checked where the call is. Null: both
    // where the call is. (Before 2026-11-28 a call `pin.f(index, height)`
    // from a nested block read the arguments on `pin` -- the outer copy's
    // index and height -- and an unqualified call read the body's names in
    // the caller's scope.)
    Element*              inline_body_elem = nullptr;

    // A Member, Call or Index written after `?.`, JavaScript's optional
    // chaining. Reading through a null handle or native object already gives
    // the type's default, so it reads as `.` does; `a?.b ?? c` uses it to
    // give c when a is null, as JavaScript does (dilc review 2026-10-19).
    bool                  optional_chain = false;
};

//-----------------------------------------------------------------------------
// Statements: the bodies of functions and handlers
//-----------------------------------------------------------------------------

struct Stmt;
struct Param;
using StmtPtr = std::unique_ptr<Stmt>;
using Block   = std::vector<StmtPtr>;

enum class StmtKind
{
    Expr,       // a call: bump(), root.tapped(taps)
    Assign,     // target = value; `x += e` arrives here as `x = x + e`
    Let,        // let name[: type] = value
    If,         // if value { body } else { else_body }; `else if` is one If in else_body
    For,        // for name in value..end { body }
    While,      // while value { body }
    DoWhile,    // do { body } while (value): the body once, then as long as value holds
    Return,     // return [value]
    Break,
    Continue,
    Block,      // { body }
};

// What an assignment writes, decided by sema.
enum class Target
{
    None,
    Local,      // a `let` variable: local
    Param,      // a parameter a handler may assign: a Keys handler's `accepted`
    Prop,       // a component property: prop
    Scroll,     // a ScrollView's offset: elem
    ElemProp,   // an element's property: elem, spec; replaces its binding, if it has one
    InstProp,   // a property of a component held here: elem, prop; its setter does the rest
    Path,       // part of a local or a property, as in p.a or xs[i]: local or prop, then path
    State,      // `state = muted`: the assigned state, which a `when` may still outrank
    BlockProp,  // a property of the element a block makes: elem, prop
    HandleProp, // a property through a handle, target->a[0]: prop
    HandleParent, // `h.parent = container`: elem is the container
    ViewDelay,  // `ListView.delayRemove = v` in a delegate: elem is the view's block
    DelegateGroup, // `DelegateModel.in<Group> = v` in a delegate: elem the block, group_bit
    Global,     // `Theme.dark = v`: global, prop
    Through,    // `window.x = v`: a Window's member through target->a[0], its ref_what
};

// One step down from a struct, list or map value: a field, or an index --
// `is_map` says an index step is a map's key, so
// dil_emit.cpp's path_write() reaches for `dil::map_ptr` (always succeeds,
// inserting if the key is new) rather than `dil::at_ptr` (bounds-checked).
struct PathStep
{
    const FieldDecl* field  = nullptr;
    Expr*            index  = nullptr;
    bool             is_map = false;
};

struct Stmt
{
    StmtKind    kind = StmtKind::Expr;
    Loc         loc;
    std::string name;                  // Let, For: the variable
    Type        decl = Type::Unknown;  // Let: the type written after ':', if any
    std::string op;                    // Assign: "=", "+=", "-=", "*=" or "/="
    bool        is_const = false;      // Let: written `const`
    ExprPtr     target;                // Assign: a name or `<id>.<name>`
    ExprPtr     value;                 // Expr, Assign, Let, Return; the condition of If
                                       // and While; the start of a For range
    ExprPtr     end;                   // For: the end of the range, exclusive
    Block       body;                  // Block, If, For, While, DoWhile
    Block       else_body;             // If

    // Filled in by sema.
    int             local = -1;        // Let, For: the local declared; Assign: the local written
    Target          tgt   = Target::None;
    PropDecl*       prop  = nullptr;
    Element*        elem  = nullptr;
    const PropSpec* spec  = nullptr;
    int             group_bit = -1;    // Target::DelegateGroup
    const GlobalDecl* global = nullptr;  // Target::Global

    // Target::Path, and a list method's list: the steps from `local` or `prop`.
    std::vector<PathStep> path;
    // Path: part of a by-reference parameter (Param::by_ref, a MouseEvent's
    // `accepted`) rather than of a local or a property.
    const Param*          path_param = nullptr;

    // For over a list: iterate over a copy, because the body may change state
    // that the list is part of.
    bool copy = false;

    // Block: one of the handlers of an event that a base and what is based on it
    // both handle (dil_inherit.cpp). They run one after the other, and a
    // `return` in one leaves that one only. handler_params: what it calls the
    // event's parameters, in order; empty for the names the event gives them.
    bool                     handler_part = false;
    std::vector<std::string> handler_params;
    // ...written `native { ... }`: its C++, and `body` is empty.
    bool                     is_native    = false;
    std::string              native;
    int                      native_line  = 0;
};

struct Local
{
    std::string name;
    Type        type     = Type::Unknown;
    bool        readonly = false;   // a `for` variable
    bool        is_const = false;   // `const x = ...`: never assigned again (what is in it may change)
    bool        used     = false;   // read or assigned somewhere
    // `var x;` -- declared with neither a value nor a type, as JavaScript
    // allows: the type is the first assignment's, and reading it before
    // that is an error.
    bool        inferred = false;
    // Declared without `: type`, so the type is the first value's: `let t = 0`
    // is an int from then on. What a real given to one later gets a warning for.
    bool        guessed  = false;
    bool        warned   = false;   // ...once
};

// A function's or a handler's statements, and every local they declare. A
// local's C++ name is l<index>_<name>, so no two ever collide or shadow.
struct Body
{
    Block              stmts;
    std::vector<Local> locals;
};

// A copy of an expression or a statement as it was written (nothing sema
// filled in). The one copier: the parser (a Component's template, read again
// for every copy) and sema each had their own, a field at a time, and the two
// had drifted -- the parser's left out inline_params and inline_body_elem --
// while every new field had to be added twice (dilc review 2027-01-01).
StmtPtr clone_stmt(const Stmt& s);

inline ExprPtr clone_expr(const Expr& e)
{
    auto c    = std::make_unique<Expr>();
    c->kind   = e.kind;
    c->loc    = e.loc;
    c->num    = e.num;
    c->unit   = e.unit;
    c->is_int = e.is_int;
    c->bval   = e.bval;
    c->text   = e.text;
    c->qual   = e.qual;
    c->op     = e.op;
    c->fields = e.fields;
    c->css_color = e.css_color;
    // `a?.b ?? c` stays optional, and a block binding keeps its own
    // statements: copied without them, `active: { ... }` on a Loader of two
    // choices was emitted as `{}`. (Its own: literal_handler() moves out of a
    // Body, so a copy sharing one would be emptied behind its back.)
    c->optional_chain = e.optional_chain;
    c->inline_fn      = e.inline_fn;
    c->inline_params  = e.inline_params;
    c->inline_body_elem = e.inline_body_elem;
    if (e.block)
    {
        c->block = std::make_shared<Body>();
        for (const StmtPtr& s : e.block->stmts)
            c->block->stmts.push_back(s ? clone_stmt(*s) : nullptr);
    }
    if (e.object)
        c->object = clone_expr(*e.object);
    for (const ExprPtr& x : e.a)
        c->a.push_back(x ? clone_expr(*x) : nullptr);
    for (const InterpPart& part : e.parts)
    {
        InterpPart q;
        q.is_expr = part.is_expr;
        q.literal = part.literal;
        if (part.expr)
            q.expr = clone_expr(*part.expr);
        c->parts.push_back(std::move(q));
    }
    return c;
}

inline StmtPtr clone_stmt(const Stmt& s)
{
    auto c    = std::make_unique<Stmt>();
    c->kind   = s.kind;
    c->loc    = s.loc;
    c->name   = s.name;
    c->decl   = s.decl;
    c->op     = s.op;
    c->is_const = s.is_const;
    c->handler_part   = s.handler_part;
    c->handler_params = s.handler_params;
    c->is_native      = s.is_native;
    c->native         = s.native;
    c->native_line    = s.native_line;
    if (s.target)
        c->target = clone_expr(*s.target);
    if (s.value)
        c->value = clone_expr(*s.value);
    if (s.end)
        c->end = clone_expr(*s.end);
    for (const StmtPtr& b : s.body)
        if (b)
            c->body.push_back(clone_stmt(*b));
    for (const StmtPtr& b : s.else_body)
        if (b)
            c->else_body.push_back(clone_stmt(*b));
    return c;
}

//-----------------------------------------------------------------------------
// Declarations
//-----------------------------------------------------------------------------

struct Param
{
    std::string name;
    Type        type = Type::Unknown;

    // A Keys handler's `accepted`: the one parameter a handler may assign.
    bool        writable = false;

    // A MouseEvent, as it is handed on: passed by reference, so the function
    // writing `mouse.accepted = false` lets the press through (its caller's
    // MouseArea reads it back). Only an lvalue is passed to one.
    bool        by_ref = false;

    // Written without a type, as in `function f(a, b)`: sema takes
    // the type from the arguments of the first call it meets, and every
    // later call is checked against that.
    bool        inferred = false;

    // `timeout: real = -1`: what a call that leaves this argument out passes
    // (JavaScript's default parameter, as ToolTip.show(text, timeout =
    // -1) has one). A literal -- a number, a string, a bool, a colour -- so it
    // means the same at every call; sema puts a copy of it into each call that
    // stops short. Shared: a Param is copied wherever a signature is.
    std::shared_ptr<Expr> def;
};

struct PropDecl
{
    Loc         loc;
    std::string name;
    // `property string icon.source` is written with a dot in DIL and is
    // one flat property underneath, whose name is this one with '_' for the
    // dot. Empty unless the property is written as part of a group.
    std::string dotted;
    Type        type = Type::Unknown;
    ExprPtr     init;
    std::string bind_native;   // verbatim C++ lvalue from `bind <expr>`, or empty

    // In a `global X native "app::jobs"`: `property int total read` is what
    // the app's app::jobs::total() answers, read again by the global's
    // refresh() -- native_get is that expression, `app::jobs::total()`.
    // `read name` names the getter, `read "expr"` the expression itself;
    // `write` (or `write setName`) a setter a .dil assignment calls.
    std::string native_get;
    std::string native_set;
    // As written, until the global's pattern makes the two above of them.
    bool        has_read = false, has_write = false;
    std::string read_word, write_word;
    bool        read_whole = false, write_whole = false;   // a quoted callee, taken as written
    Loc         read_loc;

    // `readonly property`: no C++ setter and a parent cannot set it, but the
    // component's own handlers can. `required property`: instantiating without
    // setting it is a compile error.
    bool readonly = false;
    bool required = false;

    // `persist property int page: 0`. Its value is loaded from the
    // settings store (dil_settings.h) when the component is built and written
    // back whenever it moves, under the key "<Component>.<property>". Only a
    // component's own source property may carry it: a binding would overwrite
    // whatever was restored on the first frame.
    bool persist = false;
    // `persist(key: expr)` on a property of a copy in a repeated block: what
    // tells the copies apart in the store. Sema writes one
    // when it is not given: the row's `key` or `id`, or the copy's index.
    ExprPtr persist_by;
    // Sema made persist_by from the row's key/id: the store key then also
    // carries the block's identity, so two blocks persisting one name over
    // one model stay apart; a key the user WROTE is taken as written
    // (dilc review pass 2, 2026-10-18).
    bool persist_by_made = false;
    // The store's key when it is not "<Component>.<property>": a Settings
    // property's "<category>/<name>".
    std::string persist_key;
    // ...or, when the category is not a literal, the hidden string property
    // holding it: the key is "<its value>/<persist_key>", read at completion.
    std::string persist_cat;

    // `property alias name: target.prop`: reads and writes go through, and the
    // dependency is the target's slot.
    bool        is_alias = false;
    std::string alias_obj;    // `target`
    std::string alias_prop;   // `prop`

    // `default property alias content: body.children`: where children written
    // inside an instance of this component go. Not a value, so it has no
    // getter and does not appear in the reflection tables.
    bool is_default = false;

    // The `state` sema declares for a component with `states [ ]`: readonly,
    // typed as the enum of its state names, computed from every `when` and
    // from what a handler last assigned.
    bool is_state = false;

    // `property int page <=> bar.currentIndex`: what it is linked to both
    // ways. Sema turns the link into a binding on that element and a watch
    // that writes back here (twoway_links()); the property itself is plain
    // storage, which takes the other side's value on the first recompute.
    ExprPtr twoway;
    bool    twoway_first = false;   // filled by sema: copy the other side in first

    // Declared on a child element and lowered onto the component or onto a
    // repeated block's element (Element::local_props): the element it was
    // written on, whose scope its initialiser is checked in.
    Element* scope_elem = nullptr;

    // Made by dilc, not written: what an `on<Prop>Changed` on a built-in
    // element watches -- a readonly property bound to that element's
    // property, so the ordinary change detection of a binding finds the
    // change. Not part of the component's interface: no reflection row.
    bool hidden = false;

    // Declared by the component this one is based on, and merged in
    // (dil_inherit.cpp): its name was checked where that component is written.
    bool from_base = false;

    // `property T p <=> q`, q another property of the same component: p is
    // the binding `p: q`, and a value given to p -- its setter, a handler's
    // assignment -- is given to q instead, so the binding is never replaced.
    const PropDecl* linked = nullptr;

    // Filled in by sema.
    int             slot        = -1;
    bool            derived     = false;     // it has a binding, so nothing outside sets it
    // ...unless it is also givable: a value given from outside replaces
    // the binding. Not for readonly, state, animated, state-changed
    // or model-list properties.
    bool            givable     = false;
    // The component may change it itself -- a binding, its own handlers,
    // its states or an animation -- so whatever reads it from outside polls it.
    bool            inner_changes = false;

    // A model<T>'s revision, polled; and, for a list<T>, that a repeated
    // block follows it, so what changes it says exactly what changed.
    int             rev_slot    = -1;
    bool            as_model    = false;
    Element*        alias_elem  = nullptr;   // what the alias resolves to
    const PropSpec* alias_spec  = nullptr;   // ...when it is an element's own property
    const PropDecl* alias_inst  = nullptr;   // ...when it is an instance's declared property
    char            alias_geom  = 0;         // ...or 'x' 'y' 'w' 'h' for resolved geometry
};

// `signal moved(real x)`, and `callback tapped(int)`, which is the same thing
// under its older name: emitting one runs the DIL handlers written on an
// instance, then the one C++ listener, if an app installed one.
struct CallbackDecl
{
    Loc                loc;
    std::string        name;
    std::vector<Param> params;

    // `signal finished(ok: bool) native`, in a `global X native "app::jobs"`:
    // the app's own dil::Signal<bool> of that name there (or the one
    // `native "app::jobs::done"` names), which the global's attach() connects
    // to this one -- the app's C++ emits its own signal and names no ui::.
    bool               has_native = false;
    std::string        native_word;
    bool               native_whole = false;
    std::string        native_sig;
    Loc                native_loc;

    // Filled in by sema: the component handles it itself, on its own root --
    // what a component based on another writes for the base's signals.
    bool               own_handled = false;
    // Copied in from the component this one is based on (dil_inherit): the
    // base's, at the base file's line numbers.
    bool               from_base   = false;
};

struct FuncDecl
{
    Loc                loc;
    std::string        name;
    std::vector<Param> params;
    Type               ret = Type::Void;   // no `-> type`: it returns nothing
    Body               body;

    // `-> type` was written. Without it, and with a body, sema takes the
    // return type from the body's `return` statements, 
    // return whatever they return; a body that returns nothing stays void.
    bool               ret_declared = false;
    // Filled in by sema while inferring: 0 no return seen, 1 a value was
    // returned (`ret` holds its type), 2 a bare return was seen.
    char               ret_state    = 0;

    // `property function`: an instance may give it a body of its own
    // as function-valued properties are given.
    bool               replaceable = false;
    // `property function f(): null`: replaceable, with no body -- nothing
    // until an instance gives it one, which `f != null` tells.
    bool               nullable = false;
    // Copied in from the component this one is based on (dil_inherit): the
    // base's, at the base file's line numbers.
    bool               from_base = false;

    // `override function f() { }` on a component based on another: this body
    // takes the place of the base's `f`, for the base's own calls of it too
    // (dil_inherit) -- how a CheckBox says what its click does to the one
    // press handling every button shares.
    bool               is_override = false;

    // `reads(...) native { ... }`: a C++ body, and the names it reads besides its
    // parameters. has_reads tells `reads()`, which reads nothing, from no list.
    bool                 is_native   = false;
    bool                 has_reads   = false;
    std::vector<ExprPtr> reads;
    std::string          native;
    int                  native_line = 0;   // the line its `{` is on

    // A `global X controller`'s function written with no body: native, its C++
    // the call to the registered controller's method of the same name
    // (GlobalDecl::controller).
    bool                 dispatched  = false;

    // Filled in by sema.
    std::vector<char> param_used;         // one per parameter
    bool              writes   = false;   // assigns state or emits, itself or through a call
    // A binding of its component calls it (sema): a `property function` given
    // a body at an instance must then not write (dilc review 2026-10-19, S3-4).
    mutable bool      binding_calls = false;
    bool              uses_ctx = false;   // takes the frame context: it reads a length, or writes

    // A global's function only: what its reads(...) resolved to, one entry per
    // name -- its own property, or another global's -- parallel to what
    // GlobalDecl::inputs is for a derived property.
    std::vector<std::pair<const GlobalDecl*, int>> global_inputs;

    // `reads(key id) notify paramChanged` (F4): a global's
    // function only, in place of a plain reads(...) list. A binding that
    // calls it depends on `notify`'s signal firing with the exact value this
    // call's `id`-named parameter has, not on every firing of it -- see
    // "Keyed reactive reads" in dil/README.md.
    bool                key_reads      = false;
    std::string         key_param_name;   // as parsed
    std::string         notify_name;      // as parsed
    int                 key_param     = -1;        // sema: index into params
    const CallbackDecl* notify_signal = nullptr;   // sema: resolved

    // Declared on a child element and lowered onto the component
    // (Element::local_funcs): the element it was written on, whose scope its
    // body is checked in -- its bare names are that element's first.
    Element* scope_elem = nullptr;
};

// `rows test_add { row "zero" { a: 0; want: 1 } row "neg" { a: -2; want: -1 } }`,
// written in a `TestCase`: each row's fields are checked
// against `func`'s parameters (same names, any order, all present) and become
// one row of a struct dilc synthesises, registered with dil::test's
// rows_test<Row>. TestCase-only; sema rejects it elsewhere.
struct RowField
{
    Loc         loc;
    std::string name;
    ExprPtr     value;
};
struct RowEntry
{
    Loc                   loc;
    std::string           tag;
    std::vector<RowField> fields;
};
struct RowsDecl
{
    Loc                   loc;
    std::string           func;   // the test_* function these rows belong to
    std::vector<RowEntry> rows;
};

//-----------------------------------------------------------------------------
// Element tree
//-----------------------------------------------------------------------------

using ElementPtr = std::unique_ptr<Element>;

// How width:/height: resolves.
//
// Affine is the general case -- `frac * available + offset` -- which subsumes a
// plain length (frac 0), a percentage (offset 0) and the mixed form
// `100% - 40`. Content and Fill are the two shapes that have no numeric value.
enum class SizeMode
{
    Affine,
    Content,
    Fill,
};

struct Assignment
{
    Loc         loc;
    std::string name;
    ExprPtr     value;

    // `name <=> value`: a two-way binding. Sema keeps it as the binding
    // `name: value` and adds the watch that writes the other way.
    bool        twoway = false;

    // Written on the root of a component based on another, which inherit()
    // moved onto the base's root: the user's own, though the root it is now
    // on is the base's (from_base) -- for the linter (dilc review 2026-10-19).
    bool        from_derived = false;

    // Filled in by sema: -1 when the value is constant and can be folded into
    // the constructor rather than recomputed every time something changes.
    int             slot = -1;
    const PropSpec* spec = nullptr;

    // Set instead of `spec` when the element is an instance of a component and
    // this assignment writes one of its declared properties.
    const PropDecl* inst_prop = nullptr;

    // `model: 24` on a control whose model is a list of strings: the number
    // model. The value is an int; the emitter wraps it in dil::count_strings,
    // so the control sees the rows "0" to "n-1". Set by sema.
    bool count_model = false;

    // Set instead of `spec` when the element is a Request and this assignment
    // fills one of the fields the .req declared: the write is the typed setter
    // on the request object beside the element.
    const ReqField* req_field = nullptr;

    // ...and the same for a `Query`: a property of the .qry block it names, written
    // through the typed setter on the query object beside the element.
    const QryProp*  qry_prop = nullptr;

    // Whether writing it invalidates the layout: the spec's answer for a
    // built-in element, the component's summary for an instance.
    bool geometry = false;

    // A literal-only value, as one word whichever way it was written:
    // `"end"` and `Dil.AlignRight` are both "end", `Dil.RightToLeft` is
    // "rightToLeft". Filled in by sema.
    std::string literal;

    // A ShaderEffect's `fragmentShader`, compiled for Direct3D 11 (--hlsl-fxc):
    // the ps_4_0 bytecode the generated code registers beside the GLSL. Empty
    // for every other assignment, and for every build that is not for Windows.
    std::string hlsl_bytecode;

    // The same, as SPIR-V words (--spirv-embed): the Vulkan backend's.
    std::vector<uint32_t> spirv_words;

    // The same, as Metal Shading Language source (--msl-embed): the Metal backend's.
    std::string msl_source;

    // An enum worked out while running rather than written literally --
    // a control passing its own `echoMode` through to the editor it holds.
    // The value is the name, and dilc emits the mapping from it. Set by sema.
    bool enum_expr = false;

    // KeyNavigation.*: the element it names. Filled in by sema.
    Element*    ref_target = nullptr;
    // An EffectSource through a ShaderEffectSource that hides
    // its item where it is.
    bool        hide_source = false;

    // Keys.forwardTo: the elements it names, in order. Filled in by sema.
    std::vector<Element*> ref_targets;

    // width:/height: only.
    SizeMode size_mode       = SizeMode::Affine;
    float    size_frac       = 0.0f;   // the percentage part, when constant
    bool     size_frac_const = true;   // false: the fraction varies, flush() writes it
    bool     size_off_zero   = false;  // nothing but percentages, so the offset is 0

    // Filled in by sema: a handler or function assigns this property. An
    // assignment sema added for a property that is written but never set in
    // the .dil has no value.
    bool written = false;

    // Filled in by sema: an animation element moves this property. Like
    // `written` it gets a slot for its readers, but an animation's writes leave
    // a binding in place, so it breaks nothing.
    bool animated = false;

    // Inside a positioner's transition, a value that reads ViewTransition.*: set
    // for each item the transition is played for, never a slot.
    bool per_item = false;
};

// The nodes dilc writes itself -- a default a style gives, a lowered form --
// made in one line each. Sema built them a field at a time, a dozen lines for
// `name: Theme.token` wherever one was given (dilc review 2027-01-01).
inline ExprPtr ident_expr(Loc loc, const std::string& name)
{
    auto e  = std::make_unique<Expr>();
    e->kind = ExprKind::Ident;
    e->loc  = loc;
    e->text = name;
    return e;
}

// `object.name`, the object a name: Theme.accentColor.
inline ExprPtr member_expr(Loc loc, const std::string& object, const std::string& name)
{
    auto e  = std::make_unique<Expr>();
    e->kind = ExprKind::Member;
    e->loc  = loc;
    e->text = name;
    e->a.push_back(ident_expr(loc, object));
    return e;
}

inline ExprPtr bool_expr(Loc loc, bool value)
{
    auto e  = std::make_unique<Expr>();
    e->kind = ExprKind::BoolLit;
    e->loc  = loc;
    e->bval = value;
    return e;
}

inline ExprPtr text_expr(Loc loc, const std::string& text)
{
    auto e  = std::make_unique<Expr>();
    e->kind = ExprKind::StringLit;
    e->loc  = loc;
    e->text = text;
    return e;
}

// `name: value`, as if written on an element.
inline Assignment given_value(Loc loc, const std::string& name, ExprPtr value)
{
    Assignment a;
    a.loc   = loc;
    a.name  = name;
    a.value = std::move(value);
    return a;
}

// What an `on<Something>:` block is, decided by sema.
enum class HandlerKind
{
    Clicked,     // onClicked
    Changed,     // on<Prop>Changed, on a component property: prop
    Signal,      // on<Signal>, on an instance of a component: signal_of
    Completed,   // Component.onCompleted
    Destruction, // Component.onDestruction
    Activated,   // onActivated, on the root: the app came to the foreground
    Suspended,   // onSuspended, on the root: no longer visible, and may be killed
    BackPressed, // onBackPressed, on the root: returns whether it took the key
    AppClosing,  // onClosing on the app's window: returns whether it refuses the close
    Triggered,   // onTriggered, on a Timer
    Keys,        // Keys.onPressed, Keys.onReleased, Keys.on<Key>Pressed
    StateScript, // a StateChangeScript's script, run by the component when its state is entered
    ViewEvent,   // ListView.onPooled / onReused on a delegate: rt_field says which
    InstChanged, // on<Prop>Changed on an instance of a component: inst_prop
    ElemChanged, // on<Prop>Changed on a built-in element: watched, for what it polls
    GlobalChanged, // on<Prop>Changed on a global a Connections points at: watched_global,
                   // watched_global_prop
    StackEvent,  // StackView.onActivated / onDeactivated / onRemoved on a page: rt_field is
                 // the dil::StackEvent, as a number
    FuncOverride, // `name: function(a, b) { ... }` on an instance: what replaces the
                  // component's `property function name`; func_of says which
};

struct Handler
{
    Loc         loc;
    std::string name;    // "onClicked"
    Body        body;
    // A Component.onCompleted the parser made of a StackView's
    // `initialItem: <Component>` (stack_initial_items()), for errors to name
    // what was written.
    bool        initial_item = false;

    // Filled in by sema.
    HandlerKind         kind      = HandlerKind::Clicked;
    PropDecl*           prop      = nullptr;   // Changed
    const PropDecl*     inst_prop = nullptr;   // InstChanged: the instance's own
    std::string         watched;               // ElemChanged: the element's property, as written
    // A built-in element's property the runtime does not report: the hidden
    // property sema bound to it (builtin_watches()), which the handler watches
    // as a Changed. "-" when it was refused.
    std::string         watch_prop;
    int                 edge = 0;              // ElemChanged: 1 runs on true, -1 on false, 0 on any change
    const GlobalDecl*   watched_global      = nullptr;   // GlobalChanged
    int                 watched_global_prop = -1;        // GlobalChanged
    const CallbackDecl* signal_of = nullptr;   // Signal
    // Signal, on a Connections that points at a global: the global whose
    // signal it is (signal_of is one of its `signals`).
    const GlobalDecl*   signal_global = nullptr;

    // A signal of a built-in element -- a handler's, a MouseArea's -- rather
    // than of a component: the runtime fields the listener goes into.
    std::string         rt_field;
    std::string         rt_ctx;

    // Keys.on<Key>Pressed: the key, as a number. rt_field says which of
    // onPressed and onReleased it is otherwise.
    int                 key = 0;

    // The parameters a handler is given when they are its own -- a block's
    // onItemAdded, whose item is typed by what the block makes. signal_of
    // points here then.
    std::shared_ptr<CallbackDecl> own_decl;

    // Written on the root of a component that is based on another, so it is
    // that component's to handle: `onAccepted` on the Dialog it is. Set by
    // dil_inherit; sema makes it `own_signal` when the name is one of the
    // component's signals.
    bool        from_derived = false;
    bool        own_signal   = false;

    // Made by sema, not written: a drag target's onTargetMoved, whose
    // `t.x = t.x` replaces the binding. The linter leaves it alone.
    bool        synthesized  = false;

    // Made by sema for `w <=> o`: the watch on `w` that writes `o`. It is for
    // what changes `w` where dilc cannot see it, so it passes over the value
    // the link's own binding has just given `w` (link_pushed() in dil_emit).
    bool        link_watch   = false;

    // `textFromValue: function(value, locale) { ... }`: a function literal
    // given to a component's replaceable function.
    bool                     function_value = false;
    const FuncDecl*          func_of        = nullptr;   // FuncOverride

    // `function onPicked(index, text) { ... }` in a Connections:
    // the names it gives the signal's parameters, in order.
    bool                     has_param_list = false;
    std::vector<std::string> param_names;

    // `onClicked: native { ... }`
    bool        is_native   = false;
    std::string native;
    int         native_line = 0;   // the line its `{` is on

    // Its body is several handlers' (Stmt::handler_part), a base's and its
    // derived's.
    bool        merged = false;

    // The app window's onClosing, which sema calls onAppClosing: that name is
    // dilc's, and written in a .dil it is no handler (dilc review 2027-01-01:
    // any component's root took it, and became the app's close query).
    bool        app_closing = false;

    // Filled in by sema.
    int index = -1;
};

// Every piece of C++ a handler has: its own, or those of the handlers merged
// into it -- and a function: a Window's dil_closing is given the bodies of
// several onClosing.
template <typename H, typename F>
void each_native(const H& h, F&& f)
{
    if (h.is_native)
        f(h.native);
    for (const StmtPtr& s : h.body.stmts)
        if (s && s->handler_part && s->is_native)
            f(s->native);
}

template <typename H>
bool has_native(const H& h)
{
    bool any = false;
    each_native(h, [&](const std::string&) { any = true; });
    return any;
}

//-----------------------------------------------------------------------------
// Animation and states
//-----------------------------------------------------------------------------

// Every curve Easing names, as the dil::Easing enumerator is spelled.
inline bool easing_name_known(const std::string& n)
{
    static const char* const kCurves[] = {
        "Linear",
        "InQuad",    "OutQuad",    "InOutQuad",    "OutInQuad",
        "InCubic",   "OutCubic",   "InOutCubic",   "OutInCubic",
        "InQuart",   "OutQuart",   "InOutQuart",   "OutInQuart",
        "InQuint",   "OutQuint",   "InOutQuint",   "OutInQuint",
        "InSine",    "OutSine",    "InOutSine",    "OutInSine",
        "InExpo",    "OutExpo",    "InOutExpo",    "OutInExpo",
        "InCirc",    "OutCirc",    "InOutCirc",    "OutInCirc",
        "InElastic", "OutElastic", "InOutElastic", "OutInElastic",
        "InBack",    "OutBack",    "InOutBack",    "OutInBack",
        "InBounce",  "OutBounce",  "InOutBounce",  "OutInBounce",
        "InCurve",   "OutCurve",   "SineCurve",    "CosineCurve",
        "Bezier",
    };
    for (const char* k : kCurves)
        if (n == k)
            return true;
    return false;
}

// One property named by an `animate`: `width`, `border.width`, `band.color`, or
// a component property. Which it is, sema decides.
struct AnimTarget
{
    Loc                      loc;
    std::vector<std::string> path;

    // Filled in by sema: an element's property, or a component's own.
    Element*        elem = nullptr;
    const PropSpec* spec = nullptr;
    PropDecl*       prop = nullptr;
    int             anim = -1;   // index into Info::anims
};

// `animate width, color { duration: 200ms; easing: ease-out }`, and what a
// Behavior holding one plain NumberAnimation or ColorAnimation compiles to.
struct AnimateDecl
{
    Loc                     loc;
    std::vector<AnimTarget> targets;
    bool                    has_duration = false;
    double                  ms           = 0.0;

    // The curve: a dil::Easing enumerator's name, the shaping numbers, and
    // the points of a CubicBezier (four) or a Bezier (six a segment).
    std::string             easing    = "Linear";
    double                  amplitude = 1.0;
    double                  period    = 0.3;
    double                  overshoot = 1.70158;
    std::vector<double>     points;

    double                  delay      = 0.0;   // ms
    int                     iterations = 1;     // negative for ever
    int                     direction  = 0;     // 0 normal, 1 reverse, 2 alternate, 3 alternate-reverse
};

// `band.width: 240` inside a state, and what a PropertyChanges says.
struct StateChange
{
    Loc                      loc;
    std::vector<std::string> path;
    ExprPtr                  value;

    // PropertyChanges' options: leaving the state keeps the value it set
    // (restoreEntryValues: false), and the value is worked out once, as the
    // state is entered, rather than kept as a binding (explicit: true).
    bool restore = true;
    bool expl    = false;

    // A ParentChange that does not say where the item goes keeps it where it
    // is on the screen: `keep` is 'x' or 'y', worked out as the state is
    // entered, against `keep_parent`. No value.
    char           keep        = 0;
    const Element* keep_parent = nullptr;

    // Filled in by sema.
    Element*        elem = nullptr;
    const PropSpec* spec = nullptr;
    int             ov   = -1;   // index into Info::overrides
};

// `AnchorChanges { target: tag; anchors.right: parent.right }`: one edge.
struct AnchorChangeDecl
{
    Loc      loc;
    Element* target = nullptr;   // the element whose edge changes
    int      edge   = -1;        // 0..6: left, right, hcenter, top, bottom, vcenter, baseline
    Element* to     = nullptr;   // what it follows; null for `undefined`
    char     line   = 0;         // which of its lines
};

// `ParentChange { target: card; parent: dock }`.
struct ParentChangeDecl
{
    Loc      loc;
    Element* target = nullptr;
    Element* parent = nullptr;
};

// `StateChangeScript { name: "log"; script: { ... } }`.
struct StateScriptDecl
{
    Loc            loc;
    std::string    name;
    const Handler* handler = nullptr;
};

// `open when root.expanded : { band.width: 240; in { animate ... } }`, or a
// `State { name: "open"; when: ...; PropertyChanges { } }`.
struct StateDecl
{
    Loc                      loc;
    std::string              name;
    ExprPtr                  when;      // moved into `state`'s computation by sema
    bool                     has_when = false;
    std::vector<StateChange> changes;
    std::vector<AnimateDecl> in;        // entering this state
    std::vector<AnimateDecl> out;       // leaving it
    int                      value = 0; // in the state enum; `base` is 0

    // `extend: "lit"` / `open extends lit`: everything that state does, and
    // then this one's own.
    std::string              extends;
    Loc                      extends_loc;
    const StateDecl*         base = nullptr;   // resolved by sema

    std::vector<AnchorChangeDecl> anchors;
    std::vector<ParentChangeDecl> parents;
    std::vector<StateScriptDecl>  scripts;
};

struct Element
{
    Loc                     loc;
    std::string             kind;    // Rectangle, Text, VerticalLayout, ...

    // `Material.accent: x` and its kin written on an element that has no such
    // property of its own: nothing is built for it. What it says is what every
    // read of `Material.accent` beneath this element comes to (sema
    // material_pre_pass()), as an attached property inherits down the tree.
    std::vector<Assignment> material;

    // The kind as written, when that was another name for it: ColumnLayout is a
    // VerticalLayout to everything in dilc, and a ColumnLayout in its messages.
    std::string             spelled;

    // An Instantiator written in a Menu, or in a component based on one: a
    // Repeater, whose copies are the menu's rows (sema's handler_events()).
    // Set by the loader before the bases are merged: merged, a component's
    // root is no longer the Menu it was written as.
    bool                    in_menu = false;

    // Filled in by sema: the anchors that take effect once fill, centerIn and
    // The precedence are applied, in the order left, right, horizontalCenter,
    // top, bottom, verticalCenter, baseline. Each is the element followed and
    // which of its lines: 'l' 'r' 'h' 't' 'b' 'v' 'B'. `has_anchors` when
    // anything under `anchors.` is written or read, which is when the runtime
    // needs a dil::Anchors to hold it.
    struct AnchorEdge
    {
        Element* target = nullptr;
        char     line   = 0;
    };
    AnchorEdge anchor[7];
    bool       has_anchors = false;
    // An edge whose line is chosen while running: bound with a
    // ternary, `anchors.left: wide ? parent.left : undefined`, or assigned in a
    // handler. The lines it may follow, numbered as the int its binding or
    // assignment gives (-1 none); `anchor` leaves the edge empty.
    std::vector<AnchorEdge> anchor_choices[7];
    bool                    anchor_dyn[7] = {};
    // A DragHandler's or PinchHandler's `target` (the item it is in unless it
    // says otherwise or `null`), or a MouseArea's `drag.target`: the item it
    // moves while running, whose x and y (and a pinch's scale and rotation)
    // its moves write as a handler's assignment would.
    Element*                move_target = nullptr;
    // Stands for what holds a component's root while it runs: the target a
    // root's `anchors.x: parent.x` resolves to.
    bool       root_parent_marker = false;
    // A ScrollBar written as an element: the Flickable
    // it scrolls from where its own container puts it, and on which axis.
    Element*   bar_flick    = nullptr;
    bool       bar_vertical = true;
    // A ScrollBar's part: "background" or "contentItem".
    std::string bar_part;

    // Anything under `Layout.` is written or read: the runtime needs a
    // dil::LayoutAttached beside the element.
    bool       has_layout = false;
    bool       has_layer  = false;   // the element writes layer.*
    bool       has_shader = false;   // it holds a ShaderEffect

    // A pointer handler written inside the element it watches: it is attached
    // to that element's item rather than added to its children, and it takes
    // no part in layout. MouseArea is not one of these: it is an Item.
    bool       is_handler = false;

    // Anything under `Drag.` is written, read, or dropped: the runtime needs a
    // dil::DragAttached beside the element.
    bool       has_drag = false;

    // `transform:` was written on this element: the runtime needs a
    // dil::TransformList beside it, pointing at the steps written inside it.
    bool       has_transform = false;

    // `gradient: Gradient { }` was written on this element.
    bool       has_gradient = false;

    // A Text's textFormat: 'p' plain, 'r' rich, 'a' auto, 0 not written.
    // `rich_literal` when dilc parsed the markup itself, in which case
    // `rich_plain` and `rich_runs` are what it came to and the element keeps
    // the plain runtime class; otherwise a rich Text becomes a dil::RichText.
    char                     text_format  = 0;
    bool                     rich_literal = false;
    std::string              rich_plain;
    std::vector<dil::rich::Run> rich_runs;
    std::vector<std::string>    rich_links;   // the <a href> addresses a run's `link` indexes

    // The runtime class to emit, when it is not the one the kind maps to.
    std::string runtime_override;

    // A `Request` element: the block its `request:` named, out of the catalog
    // `--requests` gave this compile. Filled in by sema; null on everything
    // else, and on a Request whose id did not resolve.
    const ReqCatalogEntry* req = nullptr;

    // A `Query` element: the block its `query:` named, out of the catalog
    // `--queries` gave this compile. The same rules as `req`.
    const QryCatalogEntry* qry = nullptr;

    // Anything under `Keys.` or `KeyNavigation.` is written: the runtime needs
    // a dil::KeysAttached or a dil::KeyNavigationAttached beside the element.
    bool       has_keys   = false;
    bool       has_keynav = false;
    // implied way back: `KeyNavigation.right: b` on `a` makes Left on
    // `b` go to `a`, unless `b` says where its Left goes itself. Each is the
    // KeyNavigationAttached field (`left`) and the element that named this
    // one the opposite way; the first in the file wins. Only between
    // elements of one scope (the same repeated block, or none).
    std::vector<std::pair<std::string, Element*>> implied_nav;

    // Anything under `Accessible.` is written: the runtime needs a
    // dil::AccessibleAttached beside the item, for the accessibility tree.
    bool       has_accessible = false;
    // A TestCase reads it through its id from outside its component
    // (Ref::Inner): the component gives it a const accessor.
    bool       test_read = false;
    // The element wrote Accessible.* but the app does not ask for
    // accessibility, so the loader stripped it. The linter must not tell the
    // author to write what was written; emit must NOT pay for the attached
    // object (dilc review pass 2, 2026-10-18).
    bool       stripped_accessible = false;
    bool       has_tip        = false;   // writes ToolTip.*: a dil::TipAttached beside it
    bool       has_piece      = false;   // writes EditableToolBar.*: a dil::ToolPieceAttached beside it

    // `ScrollBar.vertical: ScrollBar { }`: an element written as the value of an
    // attached property rather than as a child. What it is attached to places
    // and paints it; it takes no part in layout. An animation element is
    // marked "animation": a member of the component, never an item.
    std::string attached_as;

    // `overlay: true`: the element is drawn above the whole screen by a
    // dil::Popup rather than placed by its parent. It is still a member of the
    // component, and everything it holds is recomputed as usual.
    bool overlay = false;

    // `background: Rectangle { }` written on an instance: the slot of the
    // instance's component this element goes into. It is otherwise an ordinary
    // child of the instance.
    std::string slot_name;

    // `NumberAnimation on x { }`: the property a value source moves, on the
    // element it is written in. Dotted for a group, as in `on border.width`.
    std::string on_prop;
    Loc         on_loc;

    // Filled in by sema, on an animation element: each property it moves -- an
    // element's, the component's own, or one an instance declares -- and what
    // kind of value that is: 'r' real, 'i' int, 'c' color, or for a
    // PropertyAction whatever the property holds ('s' anything else).
    struct AnimRef
    {
        Loc             loc;
        std::string     name;
        Element*        elem = nullptr;   // an element's property, or an instance's
        const PropSpec* spec = nullptr;   // ...an element's
        const PropDecl* inst = nullptr;   // ...an instance's declared property
        PropDecl*       prop = nullptr;   // the component's own property
        char            type = 0;

        // Inside a Behavior, an animation naming no target moves the Behavior's
        // property, through the follower dilc puts beside it.
        Element*        behavior = nullptr;

        // Inside a Transition: a property the states change, moved through its
        // follower (Info::overrides index). A PropertyAction jumps it, or --
        // for a property that does not move smoothly -- lets its held value go.
        int             ov    = -1;
        char            how   = 0;   // 'm' move, 'j' jump, 'd' let a deferred value go

        // Inside a positioner's transition: which of the item's five it moves,
        // as dil::ViewTransitioner::Which -- x, y, opacity, scale, rotation.
        int             view  = -1;
    };

    // Inside a Transition, what an animation names: matched against what the
    // states change once that is known.
    std::vector<std::string> trans_names;
    std::vector<Element*>    trans_targets;
    bool                     in_transition = false;

    // A positioner's transition: 'a' add, 'm' move, 'p' populate,
    // and which of the item's five its animations move (bit per Which). On an
    // animation inside one, the transition. On the positioner, the slot its
    // transitions dirty while an item is on its way.
    char                     view_role  = 0;
    unsigned                 view_moves = 0;
    Element*                 view_top   = nullptr;
    int                      motion_slot = -1;

    // An AnchorAnimation's or a ParentAnimation's items, and the latter's `via`.
    std::vector<Element*>    anim_items;
    Element*                 via = nullptr;
    std::vector<AnimRef> anim_props;

    // Animator types -- RotationAnimator, ScaleAnimator, OpacityAnimator,
    // XAnimator, YAnimator -- are lowered by sema to a RotationAnimation or a
    // NumberAnimation of the one property each moves: 'r' 's' 'o' 'x' 'y', and
    // 0 for anything else. `spelled` keeps the name.
    char animator = 0;
    std::string             id;
    // The id is dilc's own, given so a watch or a `<=>` can name the element:
    // not an accessor of the generated class.
    bool                    made_id = false;
    // Written in the component this one is based on (dil_inherit.cpp): its id
    // and its own properties were checked where that component is written.
    bool                    from_base = false;
    // The root a derived component was merged onto: from_base or not (that
    // follows the id), what it holds that is from_derived is the user's own.
    bool                    derived_root = false;

    // Other names for this element, when two components were merged into one
    // and each had called the root by a name of its own (`root`, `control`).
    std::vector<std::string> id_aliases;

    bool has_id(const std::string& n) const
    {
        if (n.empty())
            return false;
        if (id == n)
            return true;
        for (const std::string& a : id_aliases)
            if (a == n)
                return true;
        return false;
    }

    std::vector<Assignment> props;
    std::vector<Handler>    handlers;
    std::vector<ElementPtr> children;

    // An Image whose `source` is a literal: dilc read the file, decoded it and
    // is carrying the pixels. `image_data` is RGBA when `image_rgba`, and the
    // PNG itself otherwise -- whichever is smaller, decided per image.
    std::string             image_path;   // as written, and as packed into assets/
    std::string             image_file;   // the file dilc read, for the manifest
    std::vector<uint8_t>    image_data;
    bool                    image_rgba = false;
    int                     image_w    = 0;
    int                     image_h    = 0;
    char                    image_force = 0;   // `decode:` -- 'b'uild, 'l'oad, or 0

    // A literal `.svg` source: what dilc compiled it to (dil_svg.h), carried as
    // paths rather than pixels. When set, image_data is empty.
    std::shared_ptr<const SvgIcon> image_svg;

    // `animate ... { }` written in this element's body, and `states [ ]`, which
    // only a component's root element may hold.
    std::vector<AnimateDecl> animates;
    std::vector<StateDecl>   states;
    bool                     has_states = false;
    Loc                      states_loc;

    // The owner of a state machine -- a component's root, or a StateGroup --
    // and whether its states were written as elements. Filled in by
    // sema; `state_enum` by the pass that declares the file's types.
    std::string              state_enum;
    int                      machine    = -1;
    bool                     element_states = false;

    // Filled in by sema: the anchors states give this element beside its own,
    // and the parents a ParentChange can move it into -- which the layout
    // model counts as well as the ones written -- with the slots that apply
    // them, and where among its parent's children it was written.
    std::vector<std::vector<AnchorEdge>> anchor_alts;
    std::vector<Element*>                alt_parents;
    std::vector<Element*>                alt_children;
    int                                  home_index = -1;
    std::vector<std::pair<std::string, int>> inst_state_slots;   // an instance's properties states change

    // Filled in by sema: the slot through which states write each property of
    // this element they change, so the layout model and every reader see them.
    std::vector<std::pair<const PropSpec*, int>> state_slots;

    // A MonthGrid, which sema made a GridLayout over Calendar.days(year, month):
    // what it was given for `month` and `year`, kept as written so that a read
    // of `<id>.month` or `<id>.year` in the delegate is that expression.
    ExprPtr     cal_month;
    ExprPtr     cal_year;

    // A repeated block: `for i in 0..count { ... }` in an element body. The
    // element is a placeholder for however many copies exist at run time.
    bool        repeat = false;
    std::string repeat_var;          // `i`
    // repeat_var was made by sema, not written: `for row in m` with a `<=>` on
    // the row needs the index to write back to (row_target()).
    bool        repeat_var_made = false;
    ExprPtr     repeat_from;
    ExprPtr     repeat_to;

    // A block over a model -- `for c[i] in m { }`, or Repeater, whose
    // delegate reads `model.x`, `modelData` and `index`.
    std::string repeat_row;          // `c`; empty when the row is not named
    ExprPtr     repeat_model;        // m
    bool        repeat_element = false;  // written as a Repeater
    Loc         repeat_model_loc;

    // One branch of `if a { } else if b { } else { }`, which has a copy
    // while its condition holds: `a`, then `!a && b`, then `!a && !b`.
    ExprPtr     repeat_cond;
    int         branch = -1;         // which branch of its `if`, from 0
    // A branch of a chain of three or more (dilc review 2026-11-01): its
    // repeat_cond is its own condition only (null for the `else`), and the
    // generated code picks the branch once, conditions left to right, rather
    // than each branch re-testing every one before it -- n*n/2 expressions.
    // The branches are consecutive children of one parent, branch 0 first.
    bool        if_chain = false;

    // An Instantiator's block, whose copies are nobody's children; a
    // block's `active`, without which it has no copies; and a Loader's
    // choice, one block per Component its sourceComponent can name.
    bool        detached = false;
    ExprPtr     repeat_active;

    // The block of a ListView, whose copies the view makes for the
    // rows in view. Detached too: the view, not the block, puts them in it.
    bool        in_view = false;

    // The block dilc makes for an element given to a repeated slot of an
    // instance (`delegate: ItemDelegate { }` on a ComboBox): one copy per copy
    // of the slot's block, each handed to the instance, which puts it in its
    // holder. Detached as well: the instance places, paints and ticks them.
    // The instance's id, and after sema the instance and the slot.
    std::string     feed_inst_id;
    std::string     feed_slot_name;
    Element*        feed_inst = nullptr;
    const SlotDecl* feed_slot = nullptr;

    // A ListView's section delegate, whose copies the view makes
    // for its section labels; and on the view, what its sections are grouped by.
    bool        view_section = false;
    std::string section_role;             // section.property, as written
    Loc         section_loc;
    bool        section_first = false;    // section.criteria: ViewSection.FirstCharacter
    int         section_labels = 1;       // section.labelPositioning, as the runtime's flags
    bool        loader_choice = false;

    // Filled in by sema: what the model is -- 'r' a range, 'i' an int, 'l' a
    // component's list<T> property (followed exactly), 'v' any other list
    // (copied, and started again when it changes), 'm' a model value, 'c' an
    // `if` branch's condition -- and
    // the type of one row. `list_prop` for 'l'.
    char        model_kind = 'r';
    Type        row_type;
    PropDecl*   list_prop  = nullptr;

    // Filled in by sema: the slots a copy's reads of its row depend on, one
    // per field read (-1: the whole row).
    std::vector<std::pair<int, int>> row_slots;

    // On a container: what DIL creates into it -- the one component
    // type, or "" with `created_mixed` when more than one -- and the slot that
    // stands for the set of them, when a binding reads its count or children.
    bool        create_target = false;
    std::string created_type;
    bool        created_mixed = false;
    int         created_slot  = -1;

    // `property` declared on the element a block makes -- one per copy.
    std::vector<PropDecl>    block_props;

    // `property` declared on any other element: what was
    // written, and the name it was lowered to -- a property of the component,
    // or, inside a repeated block, one of local_in's block_props.
    std::map<std::string, std::string> local_props;
    Element*                           local_in = nullptr;

    // `function` declared on any element but the component's root
    // allows: what the parser found, and then what sema lowered each to -- a
    // function of the component named after the element, called as
    // `id.name()` or, from the element's own code, `name()`.
    std::vector<FuncDecl>              local_func_decls;
    std::map<std::string, std::string> local_funcs;
    // ...and on an element inside a repeated block, where there is one of the
    // element per copy: each call is the body, inlined (sema inline_call()).
    std::vector<FuncDecl>              repeat_funcs;

    // A popup written in a view and moved beside the root: the view, which
    // is what it opens relative to (its dil_overlay_parent_).
    const Element*                     overlay_written_in = nullptr;

    // Where the element's own tokens start, so an inline Component's
    // element can be parsed again for each place that uses it; and on such a
    // copy, the Component it came from.
    int                      tok_begin = -1;
    std::string              from_component;

    // On the block dilc makes for an inline Component that is
    // created while running, the Component's id. It never has copies of its
    // own: create() makes them, into containers.
    std::string              creatable;

    // A ListModel, and a ListElement inside one. `list_elements` is what
    // the ListElements wrote, as one assignment list each; `row_struct` the
    // struct dilc made of their roles; `list_mutated` when a statement changes
    // it, which makes it a VecModel rather than rows compiled in.
    std::string              row_struct_name;
    const StructDecl*        row_struct   = nullptr;

    // A SortFilterModel -- its rows' type, the list property it
    // follows when that is its source, the function that filters, the key a
    // literal sortBy names (-1 none, -2 worked out while running), its three
    // slots (source, sort, filter), and how far resolving it has got.
    Type             sf_row;
    PropDecl*        sf_list   = nullptr;
    const FuncDecl*  sf_filter = nullptr;
    int              sf_key    = -1;
    int              sf_slot[3] = { -1, -1, -1 };
    int              sf_state  = 0;

    // A DelegateModel shares the fields above (its rows, its list
    // property, its slots: source, filterOnGroup, groups' revision) and has
    // groups, numbered from 1 as written, the groups a new row joins, and the
    // group a literal filterOnGroup names (-2: worked out while running). A
    // DelegateModelGroup has its name and bit. A block whose model is a
    // DelegateModel names it, for DelegateModel.in<Group> in its delegate.
    std::vector<Element*> dm_groups;
    unsigned         dm_defaults = 0;
    // A DelegateModel over a tree<T>, which shows the children
    // of `rootIndex`, and the slot that follows rootIndex.
    bool             dm_tree      = false;
    int              dm_root_slot = -1;
    int              dm_filter   = 0;
    std::string      dm_name;
    int              dm_bit      = -1;
    Element*         dm_model    = nullptr;

    // A PathView's attribute names, in the order its PathAttributes
    // first use them; a PathAttribute's index among them; and a PathView block's
    // slot for where each copy is on the path.
    std::vector<std::string> path_attrs;
    int              path_attr       = -1;
    int              path_place_slot = -1;

    // A TableView's, or a header view's: the columns it names and the
    // fields of the rows they are; its syncView; its size providers and the slot
    // their reads feed. And a table block's slot for the cell each copy shows.
    std::vector<std::string> table_column_names;
    bool             table_columns_given = false;
    // On a table's block: its delegate reads `display`, the cell as text, so
    // every column has to be something text can be made of.
    bool             table_display_read = false;
    Loc              table_columns_loc;
    std::vector<int> table_fields;
    std::string      sync_name;
    Loc              sync_loc;
    Element*         sync_target = nullptr;
    std::string      col_provider_name, row_provider_name;
    Loc              col_provider_loc, row_provider_loc;
    const FuncDecl*  col_provider  = nullptr;
    const FuncDecl*  row_provider  = nullptr;
    int              provider_slot = -1;
    int              cell_slot     = -1;
    bool             table_cells   = false;   // a table block over a table<T>: its rows are cells

    // `TableView.editDelegate: TextField { }` in a table's delegate: the element
    // it wrote is an ordinary child of the delegate's root, shown over the cell
    // while the cell is edited (`edit_delegate`), and the delegate's block names
    // it (`edit_elem`).
    bool             edit_delegate = false;
    Element*         edit_elem     = nullptr;

    // A TreeView's TreeRows, the pseudo element its model became;
    // and on that, the field of a recursive struct that holds a node's children.
    // A view over an ObjectModel, and that model; an item of one,
    // and where it is in it.
    std::string      object_model_name;
    Loc              object_model_loc;
    Element*         object_model = nullptr;
    std::vector<Element*> object_items;
    int              object_index = -1;
    const Element*   object_view  = nullptr;   // an ObjectModel: the view showing it

    std::string      tree_rows_name;
    Element*         tree_rows           = nullptr;
    int              tree_children_field = -1;
    bool                     list_mutated = false;
    int                      list_rev_slot = -1;

    // Filled in by sema.
    int         index  = -1;
    std::string var;                 // generated member name, e.g. "n_3_"
    Element*    parent = nullptr;    // null for the component's root

    // An instance of another component, rather than a built-in element.
    Component*  instance_of = nullptr;
    // ...and which of its properties a handler of the holder writes. A binding
    // here reading one of them must poll it even when the holder gives it a
    // value: the handler's setter changes it, and nothing else marks the
    // binding's readers (`to: 3` then `spin.to = 9`, review 2026-11-23e).
    std::vector<const PropDecl*> inst_written;

    // `Connections` and `Binding` are written like elements but are not: they
    // have no runtime object, take no room, and exist only as the wiring dilc
    // emits from them.
    bool        pseudo = false;

    // `Connections { target: first; onPicked: { } }`
    Element*    conn_target = nullptr;

    // `Connections { target: SomeGlobal; onPropChanged: { } }`: a Connections
    // may point at a global instead of an element; only its changed-properties
    // are reachable, since a global has no signals of its own.
    const GlobalDecl* conn_global = nullptr;

    // `Binding { on: band.color; value: …; when: … }`: what it writes, and the
    // slot that decides when.
    Element*        bind_elem = nullptr;
    const PropSpec* bind_spec = nullptr;
    int             bind_slot = -1;
    // ...or the component's own property or alias (`on: root.title`): written
    // through its setter while `when` holds, and given back its own binding,
    // or the value it had, when `when` stops holding. bind_elem is then null.
    const PropDecl* bind_prop = nullptr;

    // On a delegate: the repeated block it belongs to. On everything beneath a
    // delegate: the same block, so emission knows which object holds it.
    Element*    repeat_owner  = nullptr;
    Element*    owning_repeat = nullptr;

    // A repeated block's own numbering and its two slots: one standing for the
    // count, one for the loop variable each instance holds.
    int repeat_index      = -1;
    int repeat_count_slot = -1;
    int repeat_index_slot = -1;

    // Filled in by emission: the top of a subtree nothing can
    // change the drawing of but its layout, which the runtime then draws from
    // a recording. See mark_paint_caches() in dil_emit.cpp.
    bool paint_cache = false;
};

// `slot background: bgHolder` -- a part of a component that an instance
// may replace with an element of its own. The holder's children are the
// default; a replacement goes into the holder instead of them.
struct SlotDecl
{
    Loc         loc;
    std::string name;      // as written: `background`, or `swipe.left`
    std::string cxx;       // ...and as C++ spells it: swipe_left
    std::string holder;                 // the holder's id
    Element*    holder_elem = nullptr;  // filled in by sema
    std::string holder_kind;            // ...and what kind of container it is

    // A slot held inside a repeated block -- `for i in 0..control.count {
    // ... StackLayout { id: rowHolder } }` with `slot delegate: rowHolder` --
    // takes one element per copy, as a delegate does. Filled in by sema:
    // the block, and the component property its range runs to, which is how
    // an instance counts the copies it has to supply. `clicked pick`, written
    // after the holder, names a function of the component the element's
    // `clicked` runs with its index, as a ComboBox picks the row tapped.
    // The range may also start at a property of the component (`for i in
    // control.first..control.last`): a long list that makes copies only for
    // the rows in sight. `from_prop` is that property, "" for a block that
    // counts from 0; an instance's elements then run over the same range.
    Element*    repeat_block = nullptr;
    std::string count_prop;
    std::string from_prop;
    std::string click_fn;
    Loc         click_loc;
};

struct EnumItem
{
    Loc         loc;
    std::string name;
    bool        has_value = false;   // written `= n`
    long long   value     = 0;       // filled in by sema when not written
};

struct Component
{
    Loc                       loc;
    std::string               name;
    std::string               base;   // the root element's kind
    // The components merged into this one, `Main : ApplicationWindow` giving
    // ApplicationWindow: nearest last. What the root was written as.
    std::vector<std::string>  ancestors;
    std::vector<PropDecl>     props;
    std::vector<CallbackDecl> callbacks;
    std::vector<FuncDecl>     funcs;
    ElementPtr                root;

    // `rows` blocks (TestCase only; see RowsDecl).
    std::vector<RowsDecl>     rows;

    // `SignalSpy { id: spy; target: c; signalName: "clicked" }` elements of a
    // TestCase, taken out of the tree by sema: what each
    // listens to, and, once resolved, the signal's parameter types.
    struct SpyDecl
    {
        Loc                      loc;
        std::string              id;
        std::vector<std::string> target;      // id path; empty = the TestCase itself
        std::string              signal;
        std::vector<Type>        params;      // filled in by sema
        bool                     resolved = false;
    };
    std::vector<SpyDecl>      spies;

    // `enum ClosePolicy { NoAutoClose = 0, CloseOnEscape = 16 }` written inside the
    // component, as an enum inside a type: its values are whole-number
    // constants read `Popup.CloseOnEscape` from anywhere the component is
    // visible, and they join with `|` and `&`. Values are filled in by the parser.
    std::vector<EnumItem>     consts;

    // Declared in another file, reached through `import`: usable here, but
    // compiled by its own file's run.
    bool        imported = false;
    std::string header;    // "card.dil.h", when imported
    std::string dir;       // the directory of the .dil it came from, for images
    std::string state_enum;   // "MainScreenState", when it declares states

    // What a parent needs to know to instantiate this without re-analysing it.
    // Filled in by sema when the component itself is analysed.
    int                      passes = 1;   // layout passes its own bindings need
    std::vector<std::string> geometry_props;   // properties that can change its size
    // The root element's properties this component binds while running
    // (`width: control.size + 2`): an instance that writes one of them replaces
    // the binding, as it does a property's, so the component leaves it alone.
    std::vector<std::string> root_given;
    bool                     has_scroll = false;
    bool                     has_later  = false;
    bool                     has_watch  = true;    // until sema says: see dil_watch_due_()
    bool                     has_anim   = false;   // it, or something inside it, animates
    // It, or something inside it, links to a global's signal: a holder that
    // parks it (a reusing view's copy) calls its dil_park_()/dil_unpark_().
    bool                     has_park   = false;
    // Its sync -- and that of all it holds -- finds only what dil::globals_epoch()
    // and the scale say moved, and geometry: no bound native value, model,
    // keyed call, created children's count or app-state handler to poll. Hidden,
    // such a component is not laid out, so while the epoch and the scale stand
    // still its holder may leave its sync out (dil_sync_if_()).
    bool                     quiet_sync = false;
    // It, or an instance it holds (in a copy too), binds Accessible.name or
    // .description: its recompute has to look at dil::a11y::names_generation()
    // even at rest, or a screen reader starting never reaches the names below a
    // holder that has none of its own (dilc review 2026-11-01).
    bool                     names_below = false;

    // `default property`: the container inside this component that an
    // instance's children are added to, and what kind of container it is.
    Element*                 default_container = nullptr;
    std::string              default_kind;

    // Its replaceable parts.
    std::vector<SlotDecl>    slots;

    // Its root says `overlay: true` -- a Popup, a Menu, a Drawer. Every
    // instance of it is drawn above the screen by whatever opens it, so no
    // parent places or paints one.
    bool                     root_overlay = false;

    const SlotDecl* find_slot(const std::string& n) const
    {
        for (const SlotDecl& s : slots)
            if (s.name == n)
                return &s;
        return nullptr;
    }

    bool affects_geometry(const std::string& prop) const
    {
        for (const std::string& n : geometry_props)
            if (n == prop)
                return true;
        return false;
    }
};

//-----------------------------------------------------------------------------
// Types declared in a file
//-----------------------------------------------------------------------------

// `enum Direction { Up, Down = 4 }`, at file scope.
struct EnumDecl
{
    Loc                   loc;
    std::string           name;
    std::vector<EnumItem> items;
    bool                  imported = false;

    // Not written in the .dil: dilc put it there, because something in the file
    // reads a value of it. ReqFailure, for a screen that holds a Request. Two
    // .dil files in one namespace may each need it, so its definition is
    // written behind an include guard rather than once per file.
    bool                  builtin = false;

    // A component's (or a StateGroup's) states: `base` first, which is the
    // state "" -- and reads as that when the state is printed or compared as
    // text (`label: root.state`), not as the word dilc gave the enum value.
    bool                  states = false;
};

struct FieldDecl
{
    Loc         loc;
    std::string name;   // as DIL writes it
    Type        type;
    std::string cxx;    // the C++ member: the DIL name, except in value types (size.width is w)
};

// `struct Pair { a: int, b: string }` at file scope, or one of the value types
// sema provides: point, size, rect, font, image.
struct StructDecl
{
    Loc                    loc;
    std::string            name;
    std::vector<FieldDecl> fields;
    std::string            cxx;              // the C++ type: the DIL name, or dil::Rect for rect
    bool                   builtin  = false;
    bool                   imported = false;

    // `native struct ParamMeta class "osy::ParamMeta" header "ble/synthprotocol.h"
    // { exists: bool; name: string; ... }`: a C++ struct the app already owns,
    // used as a DIL struct -- read by value in bindings, held in a
    // `list<ParamMeta>` -- without dilc generating its definition. `cxx` names
    // the app's type (namespace included) and `header` is where it is declared;
    // each field's `cxx` is the DIL name, so the app's member names must match.
    bool                   native   = false;
    std::string            header;
};

// `global Theme { property color accent: "#7a5af0" }` at file scope: one static
// instance per UI, readable from any component and settable from C++ and from
// handlers. A property may also be bound to others, of this global or of
// another one (`property color window: dark ? "#111" : "#fff"`): it is then
// derived, has no setter, and is recomputed when it is next read after one of
// its inputs changed. A cycle is a compile error.
struct GlobalDecl
{
    Loc                   loc;
    std::string           name;
    std::vector<PropDecl> props;
    std::vector<FuncDecl> funcs;
    // `signal settingsRequested()`: what a singleton declares. Emitted by
    // calling it -- `UI.settingsRequested()` in a .dil, ui::UI::settingsRequested()
    // in C++ -- and heard, synchronously and in the order they connected, by
    // every live `Connections { target: UI }` with a handler for it.
    std::vector<CallbackDecl> signals;
    bool                  imported = false;

    // `global Cfg reflect { ... }`: its properties' reflection table (the one
    // the preview's panel uses, dil_reflect.h GlobalInfo) is built in every
    // build, not only the preview's, and reached from C++ as
    // ui::Cfg::reflection() -- what an app's settings code walks to load, save,
    // reset or export every property without naming each one.
    bool                  reflect = false;

    // `global Pins controller { function unpin(pin: PinRef) }`: its functions
    // written with no body go to an object the app registers. dilc writes the
    // interface, ui::PinsController -- one pure virtual per such function,
    // const for one a binding may call (reads(...)) -- and the app's class
    // derives from it and registers an instance: ui::Pins::set_controller(&c).
    // A function with a `native { }` body keeps it. A call while none is
    // registered does nothing (and answers its type's default), said once in
    // the log.
    bool                  controller = false;

    // `global Jobs native "app::jobs" { function cancel(id: int) }`: its
    // functions written with no body call the app's own C++ functions
    // directly -- app::jobs::cancel(id) -- with nothing between: no object to
    // register and no virtual call. The text is a namespace (or a class with
    // statics), or a pattern with {name} or {snake} in it
    // ("app::jobs::{snake}", "app::store().{name}").
    bool                  has_native_to = false;
    std::string           native_to;

    // Lowered from a .nav: `Nav.Route.book` reads its enum,
    // NavRoute, and `Nav.book.push(42)` calls its book_push.
    bool                  routes = false;

    // Filled in by sema: per property, the global properties its binding reads,
    // in the order it first reads them. Empty for a constant.
    std::vector<std::vector<std::pair<const GlobalDecl*, int>>> inputs;

    // Per property, the platform facts its binding reads --
    // `property real fontSize: 14sp` reads Screen.fontScale -- as rows of
    // dilc's kPlatform table. They make it derived just as a global input does.
    std::vector<std::vector<int>> platform_inputs;
};

// A `native { ... }` block at file scope, and the line its `{` is on.
struct NativeBlock
{
    int         line = 0;
    std::string text;
};

// `native type ProfileViewModel class "an app" header
// "model/profile/profileviewmodel.h"`: a C++ object the app owns, which DIL
// hands around -- from a global's native function to a property to a native
// element -- without reading into it. an opaque object property, as a raw
// pointer: DIL neither owns it nor keeps it alive.
struct NativeTypeDecl
{
    Loc         loc;
    std::string name;     // as a .dil writes it
    std::string cls;      // the C++ class, namespace included
    std::string header;   // where it is declared
    bool        imported = false;

    // A `native object`'s type, which sema declares beside it: the object's
    // name, and the native type it derives from (`: Base`), which a pointer to
    // it converts to.
    bool                  object  = false;
    std::string           base;
    const NativeTypeDecl* base_nt = nullptr;
};

// `native element LogDrawer : PaintedItem class "LogDrawer" header "logdrawer.h"
// { ... }`: an element the app's own C++ draws. What is written inside is its
// interface -- properties with a literal default, signals, and functions with
// no body -- and dilc writes a base class of it (`LogDrawerBase`, derived from
// dil::PaintedItem) into the declaring file's generated header, which the
// app's class derives from. Anywhere that imports the file may then write
// `LogDrawer { ... }` as it writes any element.
struct NativeElementDecl
{
    Loc                       loc;
    std::string               name;     // as a .dil writes it
    std::string               base;     // what it is in DIL's runtime: PaintedItem
    std::string               cls;      // the app's C++ class, namespace included
    std::string               header;   // where that class is declared
    std::vector<PropDecl>     props;
    std::vector<CallbackDecl> signals;
    std::vector<FuncDecl>     funcs;    // declarations only; the app defines them
    // `enum Roles { TimeRole = 258 }` written in it: constants read
    // `RoastLogViewModel.TimeRole`, as a C++ class's enum reads in a .dil.
    std::vector<EnumItem>     consts;
    bool                      imported = false;

    // `native object X [: Base] class "C" header "h" { ... }`: not an element
    // the class draws but a C++ object the component that writes `X { id: m }`
    // owns -- built with it, gone with it. dilc wraps it in `XObject`, a
    // non-visual element holding a C (the class is default-constructed),
    // whose functions call C's, whose signals are C's `Signal`-shaped members
    // (`sig.connect(fn)`), and whose properties are C's getters, polled, and
    // setters. X is a native type as well: `property X m`, and `m` wherever a
    // Base is taken. `base` is then the native type or object it derives from.
    bool object = false;
    struct Access
    {
        std::string getter, setter;   // `read g write s`
    };
    std::vector<Access> access;       // one per prop, in order
};

// `import "card.dil"`, resolved against the importing file's directory.
struct ImportDecl
{
    Loc         loc;
    std::string path;
};

// One picture this file names with a literal source, for the build to pack
// into the app beside the code. `path` is what the .dil wrote and where the
// device looks for it; `file` is where dilc read it from.
struct ImageAsset
{
    std::string path;
    std::string file;
    int         width  = 0;
    int         height = 0;
    size_t      pixels = 0;    // what its RGBA would weigh
    size_t      encoded = 0;   // what the PNG weighs
    bool        embedded_rgba = false;   // which of the two went into the binary
};

// A Component written with an id nothing in its file names: nothing is ever
// made of it, so nothing checks what it holds (dilc review 2026-10-28). dilc
// warns, and checks it in a second pass that makes it as if it were created
// (dil_main.cpp's check_unused_components()); `begin`..`end` is where it is
// written, the pass's errors inside it are the ones said.
struct UnusedComponent
{
    std::string id;
    Loc         begin;
    Loc         end;
};

struct File
{
    std::vector<UnusedComponent> unused_components;
    std::string              native;    // raw text pasted into the generated .cpp
    std::vector<NativeBlock> natives;   // the same blocks one by one, for #line
    std::vector<ImportDecl>  imports;
    std::vector<std::string> headers;   // the generated headers of everything imported
    std::vector<EnumDecl>    enums;
    std::vector<StructDecl>  structs;
    std::vector<GlobalDecl>  globals;
    std::vector<NativeTypeDecl>    native_types;
    std::vector<NativeElementDecl> native_elements;
    std::vector<Component> components;

    // Filled in by sema, for dilc to write beside the generated sources.
    std::vector<ImageAsset>  images;

    // Every regular expression written literally, compiled: the C++ of its
    // matcher, emitted once at the top of the generated .cpp. An expression
    // names one by its index (Expr::regex).
    struct RegexLit
    {
        std::string source, flags;
        std::string cxx;          // the matcher's functions, named dil_re<index>_
        int         groups = 1;
        unsigned    bits   = 0;   // dil::re::Global...
        std::vector<std::string> names;   // per group, "" when unnamed; empty when none is named
    };
    std::vector<RegexLit> regexes;
    // Sema's types for a literal with named groups (its regexp, RegexMatch and
    // RegexGroups): owned here, so they live as long as the code that names
    // them and go with the File -- not kept forever by a long --lsp run
    // (dilc review 2026-10-19). A deque, so a pointer to one stays good.
    std::deque<StructDecl> regex_structs;
};

// An element written as a value -- `label: CheckBox { onToggled: { ... } }` --
// parses as a struct literal, whose `onX: { ... }` and `onX: f()` fields are
// handlers. Takes one into `el` and answers true; false for any other field.
inline bool literal_handler(const std::string& name, ExprPtr& v, Element& el)
{
    if (!v || name.size() < 3 || name.compare(0, 2, "on") != 0 || name[2] < 'A' || name[2] > 'Z')
        return false;
    Handler h;
    h.loc  = v->loc;
    h.name = name;
    if (v->kind == ExprKind::Stmts && v->block && !v->inline_fn)
        h.body = std::move(*v->block);
    else if (v->kind == ExprKind::Call)
    {
        auto st   = std::make_unique<Stmt>();
        st->kind  = StmtKind::Expr;
        st->loc   = v->loc;
        st->value = std::move(v);
        h.body.stmts.push_back(std::move(st));
    }
    // `onTextChanged: {}`: an empty `{}` parses as an anonymous, field-less
    // struct literal; under a handler's name it is an empty body, as it is
    // in an element's (dilc review 2026-10-19).
    else if (v->kind == ExprKind::StructLit && v->text.empty() && v->a.empty())
        v.reset();
    else
        return false;
    el.handlers.push_back(std::move(h));
    return true;
}

// The element a slot's value stands for, `contentItem: Text { ... }` -- which
// parsed as a struct literal -- built from it: its `id`, its `onX:` handlers,
// and the rest as properties. One conversion for the derived root's slots
// (dil_inherit.cpp) and an instance's (dil_sema.cpp slot_values), which had
// drifted apart (dilc review 2026-10-19). `a.value` is emptied.
inline ElementPtr element_from_literal(Assignment& a, Diags& diags)
{
    ElementPtr el = std::make_unique<Element>();
    el->loc       = a.value->loc;
    el->kind      = a.value->text;
    el->slot_name = a.name;
    for (size_t f = 0; f < a.value->fields.size() && f < a.value->a.size(); ++f)
    {
        ExprPtr& v = a.value->a[f];
        if (a.value->fields[f] == "id")
        {
            if (v && v->kind == ExprKind::Ident)
                el->id = v->text;
            else
                diags.error(v ? v->loc : a.loc, "an id is a name, as in id: label");
            continue;
        }
        // `label: CheckBox { onToggled: { ... } }`: a handler, as it is in an
        // element's body.
        if (literal_handler(a.value->fields[f], v, *el))
            continue;
        Assignment fa;
        fa.loc   = v ? v->loc : a.loc;
        fa.name  = a.value->fields[f];
        fa.value = std::move(v);
        el->props.push_back(std::move(fa));
    }
    return el;
}

} // namespace dilc
