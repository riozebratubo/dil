# dil/README.md: animation, states and transitions, and --frame-time.
import io

p = 'dil/README.md'
s = io.open(p, encoding='utf-8').read()

def rep(old, new):
    global s
    assert s.count(old) == 1, repr(old[:60])
    s = s.replace(old, new, 1)

rep('''### Controls

''', '''### Animation and states

A property animates when it says so, beside it:

```dil
Rectangle {
    width: open ? 240 : 64
    color: open ? "#7a5af0" : "#2a2a34"
    animate width, color { duration: 250ms; easing: ease-out }
}
```

Every change to an animated property moves from the value on screen to the new
one: its binding recomputing, a handler assigning it, a `Binding` or a state
switching it, a C++ setter. Anything that reads the property sees it on its way,
so a label bound to `band.width` counts along with it. A change while one is
running starts again from where the value is, with the whole duration. Nothing
animates into the first frame: the first value a property is given is a jump.

What animates is any `real` or `color` — an element's, `width` and `height`
included, or a component's own declared property. Animated geometry lays the
screen out on every frame it runs, which the inspector shows. `duration` is
required and takes a unit, `ms` or `s`, so a bare number cannot mean the wrong
one; `easing` is `linear` (the default), `ease-in`, `ease-out` or `ease-in-out`,
the CSS curves. Colours move premultiplied, so fading in from transparent does
not darken on the way. A width going from `content` or `fill` to a length starts
from the size layout last gave it; going the other way is a jump.

The clock is real time, advanced by each frame's `dt`, so an animation takes as
long at 120 Hz as at 60. Each animated property is a member of the component,
advanced first thing in a frame, which writes where it got to and dirties what
reads it: a running animation is an ordinary slot that re-dirties itself until
it arrives, so the dependency graph and the layout pass count are still the ones
dilc computed. The runtime is `dil/runtime/dil_anim.cpp`, which a UI that
animates nothing does not link.

A component can have **states**, written on its root element:

```dil
states [
    open : {
        drawer.height: 72
        drawer.color: "#221d38"
        in  { animate drawer.height, drawer.color { duration: 350ms; easing: ease-out } }
        out { animate drawer.height { duration: 200ms; easing: ease-in } }
    }
    ringing when root.alarm : { pulse.color: "#e05a5a" }
]
```

`state` is a property of the component whose type is an enum of the state names
plus `base`, the state with none of them active: `MainScreenState` in C++. The
first state, in the order written, whose `when` holds is active; while none does,
the state a handler last assigned is — `state = open`, `state = base`. Assigning a
state that has a `when` is a compile error, because its condition decides it.
`state` reads like any enum property: `state == open`, `"{state}"`,
`onStateChanged`, and `card.state == CardState.lit` from outside.

A state changes elements' properties, named by id. Each property any state
changes gets one slot, which writes the active state's value, or what the element
says itself when none is active: its own binding, recomputed, or the value it was
built with, or what a handler has written since. So leaving a state restores
exactly. States do not change a component's own properties; bind those to
`state` instead, as in `glow: state == open ? 1 : 0`.

`in { }` and `out { }` say how properties move when the state is entered or
left, and take over from a property's own `animate` for that one change; entering
wins over leaving when both name a property. They can name any animatable
property, not only the ones the state changes, which is how `glow` above moves
with the state. Outside a state change a property uses its own `animate`, or
jumps if it has none.

Not yet: `StateGroup`, `extend`, `PropertyChanges`' options, and states changing
an instance's or a component's properties (v8.3); delays, the rest of the easing
curves and `cubic-bezier()` (v8.2). Inside a repeated block an `animate` works,
once per copy, but a state or a transition cannot name what is in one.

### Controls

''')

rep('''`-Scale` is `dpi / 160 * zoom` — 2.8125 × 0.5 for the moto g86 at half size.
''', '''`-Scale` is `dpi / 160 * zoom` — 2.8125 × 0.5 for the moto g86 at half size.

`--frame-time <t>` makes every frame claim to take exactly `t` (`16ms`, `0.016s`,
or a bare number of milliseconds). Animations, Timers, scroll inertia,
`--set-delay` and `--shot-delay` all run on that clock, so a shot taken after N
frames catches an animation at the same moment every time:

```powershell
.\\tools\\preview.ps1 --frame-time 16ms --set-delay 0.5 --set alarm=true --frames 44 --shot mid.bmp
```
''')

io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('README patched')
