# 8. C++ back ends

This is the chapter where Qt and DIL differ most. In Qt you write `QObject`
subclasses and *register* them with QML. In DIL your C++ is plain C++, and the
`.dil` *declares* the shape of what it uses; `dilc` generates the glue.

## The map

| In Qt | In DIL |
| --- | --- |
| singleton `QObject` (`qmlRegisterSingletonInstance`, context property) | a `global` (state DIL owns) **or** a `native type`/`native object` + `bind` (state you own) |
| `Q_PROPERTY(T x READ x WRITE setX NOTIFY xChanged)` | `native object` property `read getX write setX`; or a plain property with `bind "expr"` |
| `Q_INVOKABLE` method | `function name(...)` in a `native object`; `reads()` if it may be used in a binding |
| `signals:` on a QObject | `dil::Signal<Args...>` members (`dil/runtime/dil_signal.h`), declared as `signal` in a `native object` |
| `connect(sender, &S::sig, receiver, &R::slot)` | `sender.sig.connect(&receiver, &R::slot)`; a `.dil` signal: `screen.sig_signal().connect(...)` |
| `qmlRegisterType<T>("Ns", 1, 0, "T")` (a visual item) | `native element T : PaintedItem` |
| `qmlRegisterType<T>` (a non-visual object) | `native object T` (owned by the component that writes it) |
| a pointer to your object handed in from C++ | `native type` (non-owning pointer, compared by identity) |
| `Q_GADGET` value type | `struct` / `native struct` |
| `Q_ENUM` | `enum` in `.dil`, or in a native declaration |
| `QAbstractListModel` | `dil::Model<T>` (chapter 6) |
| `QQuickPaintedItem` | `native element : PaintedItem`, override `paint(dil::Painter&)` |
| `QTimer` | `dil::every` / `dil::after` |
| `QThread`, `QtConcurrent` | `std::thread` + `dil::post`, or `dil::SerialWorker` |
| `QSettings` | `persist property`, `Settings {}`, or `dil::settings` |
| `QTimer::singleShot(0, ...)`, queued connection | `dil::after(0, ...)`, `dil::post(...)` |
| `QCoreApplication::applicationState` | `Application.state`, `onActivated`, `onSuspended` |

## Style A — a `global` your C++ feeds

Best for "state a service publishes for screens to read".

```dil
global App {
    readonly property bool  connected: false
    readonly property real  temperature: 0
    signal toast(string text)
}
```

```cpp
ui::App::set_temperature(t);       // readonly for .dil handlers; C++ sets it
ui::App::toast("connected");       // a global signal, delivered next frame if between frames
```

Every global property carries a version counter bumped on a real change; a
component that reads one compares the counter once per frame in `sync()` and
dirties exactly the bindings that read that property. A theme change recolours
everything in one frame.

## Style B — `bind` a property to a C++ expression

```dil
native {
#include "app_state.h"
#include "dil/net/dil_net.h"
}
Screen : VerticalLayout {
    property int frames: 0 bind "app::state.frames"
    property int inFlight: 0 bind "dil::net::in_flight()"
}
```

`bind` takes a quoted C++ expression of the property's type. It is read **once
per frame drawn** and the setter is called only if the value changed — so a bound
property that sits still costs one comparison. This replaces the pattern
"Q_PROPERTY + NOTIFY signal + context property" for read-mostly state. It costs
you a poll, not a signal; the price is bounded and cheap.

Reading a C++ value like this **cannot wake an idle app**: if the C++ changes it
on another thread, call `app.request_frame()` (or `dil::wake_host()`), or
`dil::post` the change.

## Style C — `native` functions and handlers

```dil
Screen : VerticalLayout {
    id: root
    property string title: "Hello"
    property int    taps:  0

    function titleHash() -> int reads(title) native {
        uint32_t h = 2166136261u;
        for (char ch : self.title()) { h ^= (uint8_t)ch; h *= 16777619u; }
        return (int)(h & 0x7fffffffu);
    }
    Text {
        text: "hash {root.titleHash()}"
        onClicked: native { self.set_taps(0); }
    }
}
```

In a native body:

| name | is |
| --- | --- |
| parameters | by their `.dil` names |
| `self` | the component: `self.taps()`, `self.set_taps(v)` (dirties dependents), `self.emit_tapped(n)` |
| each element with an `id` | a reference of its runtime type (`list` is `dil::ScrollView&`) |
| `c` | the frame context; fields are in **pixels** and `c.scale` converts dp → px |

The body is pasted into the generated `.cpp` between `#line` directives, so C++
errors point at the `.dil` line.

**The crucial rule — `reads(...)`.** `dilc` can't see what C++ reads, so a native
function used in a *binding* says it:

- `reads(title, list.offset)` lists what it reads besides its parameters; a
  binding calling it depends on exactly those. The function is then `const`
  (`self` and elements are const), so a write doesn't compile.
- `reads()` — nothing but its parameters.
- No `reads` list — it may do anything, so only a **handler** can call it (directly
  or through other functions).
- A native *handler* needs no list.

Assigning an element's field from C++ (`band.color = ...`) **bypasses DIL**:
nothing that reads it recomputes, and a binding on it will overwrite the value.
Set component properties through `self.set_<name>()` instead.

This is the counterpart to Qt's `NOTIFY` discipline: in Qt you emit a signal so
the engine knows a value changed; in DIL you tell `dilc` what a function reads
and go through the setters so the dirty bits get set.

## Style D — native declarations: the `qmlRegisterType` replacement

Written at file scope; the header is included by the generated one.

```dil
native type RoastLog class "app::RoastLog" header "app/roastlog.h"

native object ProfileViewModel class "ProfileViewModel" header "viewmodel.h"
{
    function hasProfile() -> bool reads()
}

native object ProfileEditModel : ProfileViewModel class "ProfileEditModel" header "editmodel.h"
{
    readonly property real energy read getEnergy
    property int crackTime read getCrackTime write setCrackTime
    function loadProfile(id: int) -> bool
    function select(row: int, on: bool, palette: list<string>) -> list<int>
    signal pointsChanged()
}

native element ProfileDrawer : PaintedItem class "ProfileDrawer" header "profiledrawer.h"
{
    property ProfileViewModel profileModel
    property bool showRor: false
    readonly property bool hasPreview: false
    signal imageSaved()
    function setOption(key: string, value: string)
}
```

### `native type` — an object the app owns

A non-owning pointer (`app::RoastLog*`), null until given, compared by identity,
passed through properties, parameters, returns and native element properties.
DIL never reads into it.

### `native object` — an object a component owns

```dil
ProfileEditModel { id: model }        // built with the component, destroyed with it
Button { onClicked: model.loadProfile(7) }
Connections { target: model; onPointsChanged: refresh() }
```

- Default-constructed with the component's instance and destroyed with it; in
  the tree but not in the picture (like a Timer).
- **Properties are the class's getters**, read every frame they are read
  (`read getEnergy`) and, unless `readonly`, written through its setter
  (`write setCrackTime`). This is polling, not `NOTIFY`.
- **Functions** are called from handlers; one marked `reads()` may be called
  from a binding and is re-evaluated only when its arguments change — "as QML
  treats a Q_INVOKABLE".
- **Signals** are `dil::Signal<Args...>` members of the class (or of any type
  with a `connect(callable)`, the shape of most signal libraries). They are
  raised at once when emitted inside a frame, otherwise at the start of the
  next, on the frame thread.
- `model` is also a **value of the object's type**: `profileModel: model` gives
  it to a native element; `property ProfileEditModel m` holds one. A null `m`
  calls nothing and answers the return type's zero.
- `: Base` names the native type it derives from; pointers convert as in C++.

Functions of native declarations take and return `int`, `real`, `bool`, `string`,
`color`, a `native type`, or a `list` of the first five (a `std::vector` by value).
**Not** arbitrary structs or `QVariant`. If a call needs more, use a `native
struct`.

A native object's property read *through* another property that holds the object
(`log.yellowingTime`) is polled each frame like an element property.

### `native element` — your custom-painted item

`dilc` writes `ProfileDrawerBase : dil::PaintedItem` into the header with each
property's storage, getter and setter (a setter repaints), a listener per signal
raised by `emit_<name>(...)`, and the functions as pure virtuals. Your class
derives from it and overrides `paint(dil::Painter&)`. It must live in a file of
its own that the screens import.

```cpp
class ProfileDrawer : public ProfileDrawerBase
{
public:
    void paint(dil::Painter& p) override;   // `dil/runtime/dil_painted.h`: QPainter's subset
    void setOption(const std::string& k, const std::string& v) override;
};
```

`dil::Painter` is a `QPainter` subset. `update()` on a painted item repaints
it. A `readonly` property is the class's to set and is read back polled. For
imperative drawing *inside* a `.dil`, `Canvas { onPaint: ... }` is QML's
Context2D, all of it, retained as Qt's is; `Shape`/`ShapePath` with every `Path`
element, `ShaderEffect` (one per element, with a vertex stage and other items as
textures) and `MultiEffect` are there too.

### What replaced `Q_GADGET`

```dil
native struct ParamMeta class "osy::ParamMeta" header "ble/synthprotocol.h" {
    exists: bool
    name:   string
    min:    real
    max:    real
}
```

Listed field names must match the C++ members. A native struct in the global
namespace gets `operator==` there; **don't give your struct its own
`operator==`** as well — it's an ambiguous overload.

## Calling into the screen from C++

Every generated component has getters, setters, and accessors for elements with
ids:

```cpp
ui::MainScreen& screen = *app.screen_as<ui::MainScreen>();
screen.set_title("from C++");
screen.first().set_label("instance with an id");
screen.emit_tapped(3);                        // and screen.tapped_signal().connect(...) to listen
dil::Handle<ui::Card> card = screen.create<ui::Card>(screen.board());
```

`callback`/`signal tapped(int)` gives C++ `dil::SignalRef<int> tapped_signal()`,
which connects as in Qt: see "Signals and slots in C++" below.

A generated header's types (enums, structs) are in the component's namespace, so
`screen.set_mood(ui::Mood::Busy)` works.

**Setting from C++ vs. from a handler:** both go through `set_<name>()`, which ORs
the dirty mask; what depends on it is recomputed in that frame. A derived
property given a value from C++ **replaces its binding** (QML's rule).

## Signals and slots in C++

`dil/runtime/dil_signal.h` is Qt's `connect` without `moc`. A signal of your
own is a member:

```cpp
#include "dil/runtime/dil_signal.h"

struct Thermostat
{
    dil::Signal<double>      changed;   // 8 bytes; emitting to nobody is one test
    dil::Signal<int, std::string> failed;
};

struct Panel : dil::Receiver             // optional 8-byte base: QObject's auto-disconnect
{
    void show(double c);
};

Thermostat t;
Panel      panel;
t.changed.connect([](double c) { printf("%.1f\n", c); });   // lives as long as t
t.changed.connect(&panel, &Panel::show);                       // dropped when panel goes
t.failed.connect(&panel, [](int code) { /* first argument only */ });
dil::ScopedConnection c = t.changed.connect([](double) {});   // dropped with c
t.changed.connect([](double) {}, dil::queued);                 // Qt::QueuedConnection
t.changed(21.5);                                               // emit
```

| Qt | DIL |
| --- | --- |
| `connect(&t, &T::changed, &p, &P::show)` | `t.changed.connect(&p, &P::show)` |
| `connect(&t, &T::changed, ctx, lambda)` | `t.changed.connect(ctx, lambda)` |
| `connect(...)` returns a `QMetaObject::Connection` | `connect()` returns a `dil::Connection` (`disconnect()`, `connected()`) |
| receiver destroyed: disconnected | the same for a `dil::Receiver` or a DIL component; keep the `Connection` (or a `dil::ScopedConnection`) for anything else |
| a slot taking fewer arguments | the same |
| signal to signal | `a.changed.connect(b.changed)` |
| `Qt::QueuedConnection` | `connect(f, dil::queued)` |
| emit from another thread (AutoConnection) | delivered on the frame thread at the top of the next frame, arguments copied |

A signal a `.dil` declares is connected the same way, through the typed
reference the generated header gives: `screen.picked_signal().connect(...)` on a
component, `ui::UI::toast_signal().connect(...)` on a global. What C++ connects
runs after the `.dil`'s handlers, and goes when the instance does.

Connect on the frame thread; a worker only emits (a debug build asserts it).
An emit off the frame thread is delivered by the frame loop, so a program with
none -- a console tool -- hears only what it emits on its own thread. A
`dil::Signal` copied or moved is a new signal with nothing connected, as a
QObject cannot be copied at all: a class held by value in a `std::vector` loses
its connections when the vector grows, so hold such objects by pointer.

What it costs: a `dil::Signal` is one pointer, and a component pays nothing
until something connects to it. A connection is one 64-byte link from a pool,
with the listener stored in it when its captures fit in 16 bytes (`this` and one
more), so connecting and emitting allocate nothing once the pool has grown.
Emitting walks the listeners in place; a listener may connect, disconnect, or
destroy the sender while it runs.

## Threads: one frame thread

Everything DIL runs is on the frame thread: bindings, handlers, network
callbacks, `dil::after` callbacks, native-object signal deliveries. So:

```cpp
std::thread([] {
    std::string key = derive_slowly();
    dil::post([key] { screen_state::set_key(key); });   // frame thread, next frame
}).detach();
```

- `dil::post()` is the one call any thread may make; the task runs at the top of
  the next frame, before timers and frame-task hooks, in posted order, and wakes
  an idle host.
- `dil::SerialWorker` (`dil/runtime/dil_worker.h`) is one thread with a queue and
  an optional recurring `tick(ms, fn)`. Lazily started, stopped by destructor
  (dropping queued tasks). Use it for a device link or an embedded engine.
- `dil::Coalescer<Key, Value>` batches last-value-per-key on a fixed window with
  an immediate lane (`put_now`) — what a 20 Hz knob-write loop needed.

```cpp
dil::SerialWorker io;
io.tick(50, [] { ctrl->flush_writes(); });
io.post([frame] { link->send(frame); });
```

There is no `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`; `dil::post`
is its replacement. No `QObject` thread affinity to think about.

## Timers from C++

```cpp
#include "dil/runtime/dil_after.h"
dil::TimerHandle tick = dil::every(60000, [] { scheduler::check(); });
dil::after(0, [] { queue::pump(); });      // "once this stack has unwound"
tick.cancel();
```

Callbacks run on the frame thread from the frame-task hook; a timer asks the host
for a frame at the soonest deadline, so an idle app sleeps until then. Nothing
runs while the host draws no frames (activity without a window); what fell due
runs once on the first frame back — an `every` doesn't replay missed intervals.
Start and cancel from the frame thread. At most **16 frame-task hooks** may be
installed (a module handing work to the frame thread installs one).

## Persistence

- `persist property int page: 0` — saved as `"<Component>.<property>"` in one
  text file in internal storage; read back when the component is built (so the
  default is what a first run gets), written whenever it moves (write-through via
  temp + rename). bool/int/real/string/color, and -- kept as JSON text -- a
  list, a struct or an enum (an enum by its value's name). A `persist` property
  in a repeated block is kept per copy, under the row's `key`/`id` field or its
  index, or under `persist(key: expr)`. Only a property the component owns can
  persist (not a computed one, an alias, a `bind` or a `state`). A `persist`
  property animated every frame writes the file every frame.
- QtCore's `Settings { category: "x"; property int a; property alias b: foo.text }`
  also exists; an alias persists through its getter/setter.
- From C++: `dil/runtime/dil_settings.h` (`dil::settings::set_autoflush(false)`
  holds writes for a burst). The preview keeps values only with
  `--settings <file>`.

## Lifecycle

```dil
onActivated: refresh()      // came to the foreground
onSuspended: save()         // stopped being visible (suspended or hidden)
```

`Application.state` is `"active" | "inactive" | "suspended" | "hidden"`. They
count transitions, so a suspension and the return that ended it both run even
with no frame between them. On Android the host builds one frame the moment the
app is stopped (no GL), so `onSuspended` runs before the process can be killed.
Use it in place of `Qt.application.onStateChanged`.

## Frame scheduling for your own code

An idle screen draws nothing. Things that change by themselves say so. If your
C++ changes something on screen by itself, call `dil::want_next_frame()` or
`dil::want_frame_at(t)`; from another thread use `dil::wake_host()` /
`app.request_frame()`. A missing wake is why "my screen only updates when I touch
it".

