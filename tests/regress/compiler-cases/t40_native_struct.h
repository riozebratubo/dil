// Probe header for t40_native_struct.dil (F5): a plain C++
// struct the app already owns, used as a DIL `native struct`. Field names
// match the .dil's exactly, which is what F5 requires.
#pragma once
#include <string>

struct Blob
{
    bool        ok = false;
    std::string label;
    float       amount = 0.0f;
};
