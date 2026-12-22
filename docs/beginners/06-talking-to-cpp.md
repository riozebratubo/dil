# 6. Talking to C++

**Modules:** `dil/runtime` (the generated classes, `bind`, `native`, globals,
`dil::post`) and `dil/app` (`dil_main`).

A screen can do a lot on its own. When it needs your own code — a calculation,
a file, a database, a device — that code is C++, and this page shows the four
ways a screen and C++ reach each other. It assumes you can read a little C++;
if you cannot yet, read [C++ for DIL](../CPP_FOR_DIL.md) first.

| you want | use |
| --- | --- |
| the screen to **show** a C++ value | `bind` |
| a tap to **run** C++ | a `native` function |
| C++ to **change** what the screen shows | a `global`, or the screen's setters |
| C++ on **another thread** to report back | `dil::post()` |

## 1. Showing a C++ value: bind

```dil
native {
namespace app { inline int downloads = 0; }
}

Stats : Column {
    property int downloads: 0 bind "app::downloads"

    Text { text: "{downloads} files downloaded" }
}
```

`native { ... }` at the top of a file is C++, copied as it is into what dilc
writes. Usually it is one `#include` of your own header.

`bind "app::downloads"` means: once per frame drawn, read this C++ expression,
and if it changed, set the property. The text follows.

## 2. Running C++ from a tap: native functions

A function whose body is C++ is marked `native`:

```dil
native {
#include <string>
namespace app { inline std::string reversed(const std::string& s) { return std::string(s.rbegin(), s.rend()); } }
}

Reverser : Column {
    property string input: "hello"
    property string output: ""

    function reverse() native {
        self.set_output(app::reversed(self.input()));
    }

    TextField { text: input; onTextChanged: { input = text } }
    Button { text: "Reverse"; onClicked: { reverse() } }
    Text { text: output }
}
```

Inside the body, `self` is the component. Each property `x` has a getter
`self.x()` and a setter `self.set_x(value)`. Using the setter (not some other
way of changing the value) is what makes the screen update.

A native function that a **binding** calls must say what it reads, with
`reads(...)`, because dilc cannot see inside C++:

```dil
Hasher : Column {
    property string title: "DIL"

    function hash() -> int reads(title) native {
        unsigned h = 5381;
        for (char ch : self.title()) h = h * 33 + (unsigned char)ch;
        return (int)(h & 0x7fffffff);
    }

    TextField { text: title; onTextChanged: { title = text } }
    Text { text: "hash: {hash()}" }
}
```

## 3. C++ changing the screen: globals

A `global` is a set of properties every screen can read, and C++ can set:

```dil
global Player {
    property string song: ""
    property bool   playing: false
}

NowPlaying : Column {
    Text { text: Player.playing ? "Playing {Player.song}" : "Stopped" }
}
```

From your C++, anywhere on the UI thread:

```cpp
#include "hello.dil.h"      // the header dilc wrote for the file that declares the global

void on_song_started(const std::string& title)
{
    ui::Player::set_song(title);
    ui::Player::set_playing(true);
}
```

Every screen that reads `Player.song` updates in the same frame. Globals are
the usual way to publish an app's state — the signed-in user, a download's
progress — from C++.

## 4. Work on another thread: dil::post

Everything the screen does happens on one thread, the **frame thread**. Slow
work — a big file, a long calculation — belongs on a thread of its own, so the
screen keeps moving. When it is done, hand the result back with `dil::post()`:

```cpp
#include "dil/runtime/dil_after.h"   // dil::post
#include <thread>

void count_words_in_background(std::string path)
{
    std::thread([path] {
        int words = count_words(path);          // slow, on this thread
        dil::post([words] {                     // runs on the frame thread, next frame
            ui::Library::set_wordCount(words);
        });
    }).detach();
}
```

Never call a setter from another thread directly: always go through
`dil::post()`. DIL's own modules (network, Bluetooth, files) already call you
back on the frame thread, so you only need this for threads you start.

## Where to put the C++

In the app's `main.cpp`, or better in `.cpp`/`.h` files of your own listed in
`CMakeLists.txt`:

```cmake
dil_app(
    SOURCES main.cpp library.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/hello.dil)
```

and included from the `.dil` with a `native { #include "library.h" }` block.

## Next

- [C++ for DIL](../CPP_FOR_DIL.md) — the C++ you need, and every way C++ and
  DIL meet, in detail
- [7. Networking](07-networking.md) — the first of the module guides
