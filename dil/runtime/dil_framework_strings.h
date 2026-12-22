// The words DIL itself draws; defined at the end of dil_i18n.cpp.
#pragma once

#include <string>

namespace dil {

enum class FrameworkString : int
{
    Cut       = 0,
    Copy      = 1,
    Paste     = 2,
    SelectAll = 3
};

// In the active language: the app's .po translation (context "DIL" or plain),
// else DIL's own table for the languages it ships, else English.
std::string framework_string(FrameworkString which);

} // namespace dil
