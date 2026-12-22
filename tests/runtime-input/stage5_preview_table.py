# v6 stage 5: the preview's inspector asks the component for each element as an
# item, and a validator is not one.
#
#   python tests/runtime-input/stage5_preview_table.py
from patchlib import patch

patch('dil/compiler/dil_emit.cpp', [
    ("            if (e->pseudo || e->is_handler)\n"
     "            {\n"
     "                o << \"    case \" << e->index << \": return nullptr;   // \" << e->kind\n",
     "            if (e->pseudo || e->is_handler || e->attached_as == \"validator\")\n"
     "            {\n"
     "                o << \"    case \" << e->index << \": return nullptr;   // \" << e->kind\n"),
])
