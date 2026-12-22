#pragma once

// What layout_canvas.dil's native block reaches: the one call it makes, when a
// node of the document being edited runs an action. Defined in layout_editor.cpp.
#include <string>

namespace panelui {
void editor_action(std::string name, std::string node_id);
}
