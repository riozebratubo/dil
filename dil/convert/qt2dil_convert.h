// qt2dil - the pipeline: the stages in the order main runs them.
#pragma once

#include "qt2dil.h"

namespace qt2dil {

// Converts opt.in_dir into opt.out_dir and writes the reports. 0 on success (the conversion
// always completes; what could not be converted is in the report), nonzero when the input could
// not be read or the output not written.
int run_conversion(const Options& opt, Report& rep);

} // namespace qt2dil
