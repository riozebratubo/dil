// The demo's C++ side, as main.cpp sees it.
//
// This was src/demo_hooks.h until v13, when the host stopped calling into the
// app through fixed hook names: dil::Application takes the app's per-frame code
// as run()'s callback, and anything once-only the app simply does before run().
// What is left is an ordinary header declaring an ordinary function.
#pragma once

namespace demo {

// Registers the picture provider `source: "image://swatch/<hex>"` reaches.
void install_image_providers();

} // namespace demo
