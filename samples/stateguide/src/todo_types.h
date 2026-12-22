#pragma once

// The row stateguide.req maps its array into, and the model it fills. A plain
// header (not a generated one) so that the generated stateguide.req.h can
// include it without waiting for dilc; globals.dil names the struct as a
// `native struct`, so the screen reads the very rows the mapping wrote.

#include "dil/runtime/dil_model.h"

#include <string>

namespace app {

struct Todo
{
    int         id = 0;
    std::string title;
    bool        completed = false;
};

inline dil::VecModel<Todo>& todos()
{
    static dil::VecModel<Todo> m;
    return m;
}

inline dil::Model<Todo>* todo_rows() { return &todos(); }

} // namespace app
