#!/usr/bin/env python3
"""v8 stage 1: dil_anim.h/.cpp use the shared easing library (dil_easing.*)."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patch import edit

H = "dil/runtime/dil_anim.h"
edit(H, '''// Only a component that animates something includes this header; the one
// out-of-line function, the easing curves, is its own translation unit.
#pragma once

#include "dil/runtime/dil.h"

namespace dil {

// CSS's and Slint's named curves. v8.2 adds the rest and cubic-bezier().
enum class Easing : uint8_t { Linear, EaseIn, EaseOut, EaseInOut };

// How a change moves: over how long, along which curve. No duration is a jump.
struct AnimSpec
{
    float  ms     = 0.0f;
    Easing easing = Easing::Linear;
};

// Progress `t`, 0 to 1, bent along the curve. dil_anim.cpp.
float ease(Easing e, float t);
''', '''// Only a component that animates something includes this header. The curves
// are dil_easing.cpp and the one out-of-line function here is dil_anim.cpp,
// each its own translation unit. The animation elements -- NumberAnimation and
// the rest -- come in with it, from dil_animation.h.
#pragma once

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_animation.h"
#include "dil/runtime/dil_easing.h"

namespace dil {

// How a change moves: over how long, along which curve. No duration is a jump.
struct AnimSpec
{
    float       ms     = 0.0f;
    EasingCurve easing = Easing::Linear;
};
''')
edit(H, '''    float   elapsed_ = 0.0f;   // ms
    float   ms_      = 0.0f;
    Easing  easing_  = Easing::Linear;''', '''    float       elapsed_ = 0.0f;   // ms
    float       ms_      = 0.0f;
    EasingCurve easing_;''')

C = "dil/runtime/dil_anim.cpp"
with open(C, encoding="utf-8", newline="") as f:
    s = f.read()
crlf = "\r\n" in s
start = s.index("namespace {")
end = s.index("bool Anim::step")
s = s[:start] + s[end:]
s = s.replace("// DIL animation: advancing a value, and the easing curves. See dil_anim.h.",
              "// DIL animation: advancing a value. See dil_anim.h; the curves are dil_easing.cpp.")
with open(C, "w", encoding="utf-8", newline="") as f:
    f.write(s)
print("patched", C)
