# "A ScrollView holds exactly one child" counted everything written inside it,
# so a ScrollIndicator attached to it, or a TapHandler written in it, made it
# refuse its one real child. Neither is a child: count what is laid out.
#
#   python tests/runtime-input/fix_scrollview_children.py
from patchlib import patch

patch('dil/compiler/dil_sema.cpp', [
    ("    static int repeat_free_children(const Element& e)\n"
     "    {\n"
     "        int n = 0;\n"
     "        for (const ElementPtr& ch : e.children)\n"
     "            n += ch->repeat ? 2 : 1;\n"
     "        return n;\n"
     "    }\n",
     "    static int repeat_free_children(const Element& e)\n"
     "    {\n"
     "        // What is written inside but is not laid out -- a Connections or a\n"
     "        // Binding, a pointer handler, a scroll bar attached here -- is no child.\n"
     "        int n = 0;\n"
     "        for (const ElementPtr& ch : e.children)\n"
     "        {\n"
     "            if (ch->kind == \"Connections\" || ch->kind == \"Binding\" ||\n"
     "                is_pointer_handler(ch->kind) || !ch->attached_as.empty())\n"
     "                continue;\n"
     "            n += ch->repeat ? 2 : 1;\n"
     "        }\n"
     "        return n;\n"
     "    }\n"),
])
