// What a ```cpp checked example in the documentation is compiled against.
//
// doc-examples.ps1 puts each such block in a translation unit of its own,
// after this header and after whatever #include lines the block itself
// carries, and runs the NDK's clang over it with -fsyntax-only. Nothing is
// produced and nothing is linked: the point is that the example says something
// the compiler agrees with, so a rename in dil::net or dil::json is caught by
// the documentation as well as by the code.
//
// The one thing an example needs that a real app gets from dilc is a screen
// with setters on it, which is what Screen below stands for: the members dilc
// writes for `property bool busy`, `property string outcome` and their like.
// It is declared and never defined, which is all a syntax check needs.
#pragma once

#include "dil/json/dil_json.h"
#include "dil/net/dil_net.h"
#include "dil/test/dil_test.h"

#include <stdio.h>

#include <string>
#include <vector>

// A generated screen, as far as an example is concerned. `screen` is the one
// an example writes to; a real one is reached through
// dil::Application::screen_as<T>(), or is the `self` a native block is given.
struct Screen
{
    void set_busy(bool);
    void set_outcome(const std::string& text);
    void set_payload(const std::string& text);
    void set_bytes(int n);
    void set_progress(float fraction);
    void set_netStatus(const std::string& text);
    void set_online(bool on);
    void set_title(const std::string& text);
    void set_author(const std::string& text);
    void set_count(int n);

    std::string url() const;
};

extern Screen screen;
