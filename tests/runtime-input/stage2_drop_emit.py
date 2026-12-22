# v6 stage 2: emitting `Drag.*` and DropArea.
#
#   python tests/runtime-input/stage2_drop_emit.py
from patchlib import patch

patch('dil/compiler/dil_ast.h', [
    ("    // A pointer handler written inside the element it watches: it is attached\n"
     "    // to that element's item rather than added to its children, and it takes\n"
     "    // no part in layout. MouseArea is not one of these: it is an Item.\n"
     "    bool       is_handler = false;\n",
     "    // A pointer handler written inside the element it watches: it is attached\n"
     "    // to that element's item rather than added to its children, and it takes\n"
     "    // no part in layout. MouseArea is not one of these: it is an Item.\n"
     "    bool       is_handler = false;\n"
     "\n"
     "    // Anything under `Drag.` is written, read, or dropped: the runtime needs a\n"
     "    // dil::DragAttached beside the element.\n"
     "    bool       has_drag = false;\n"),
])

patch('dil/compiler/dil_emit.cpp', [
    # ---- writing Drag.active is a call, so the drag starts at once ----------------
    ('        const std::string on = k.of(&e);\n'
     '        const std::string f  = element_item(e, on) + "." + spec->field;\n'
     '        const std::string A  = an ? on + an->var : std::string();\n'
     '        if (spec->sink == Sink::Size)\n',
     '        const std::string on = k.of(&e);\n'
     '        const std::string f  = element_item(e, on) + "." + spec->field;\n'
     '        const std::string A  = an ? on + an->var : std::string();\n'
     '        if (spec->sink == Sink::DragActive)\n'
     '        {\n'
     '            const std::string it = element_item(e, on);\n'
     '            return "dil::drag_set_active(" + it + ", *" + it + ".drag, " +\n'
     '                   ex(v, k.plain()) + ");";\n'
     '        }\n'
     '        if (spec->sink == Sink::Size)\n'),

    ('        else if (s.spec->sink == Sink::ImageSrc)\n'
     '        {\n'
     '            // Reads the file and decodes it, and does nothing when the path is\n'
     '            // the one it already has.\n',
     '        else if (s.spec->sink == Sink::DragActive)\n'
     '        {\n'
     '            o << in << write_value(s.spec, *s.elem, *s.value, nullptr, "", k) << "\\n";\n'
     '        }\n'
     '        else if (s.spec->sink == Sink::ImageSrc)\n'
     '        {\n'
     '            // Reads the file and decodes it, and does nothing when the path is\n'
     '            // the one it already has.\n'),

    # ---- and where a binding recomputes it -------------------------------------
    ('        // A source worked out while running: its setter reads the file and\n'
     '        // decodes it, and does nothing at all when the path has not changed.\n'
     '        if (a.spec->sink == Sink::ImageSrc)\n'
     '            return on + e.var + ".set_source(" + ex(*a.value, member) + ");";\n',
     '        // A source worked out while running: its setter reads the file and\n'
     '        // decodes it, and does nothing at all when the path has not changed.\n'
     '        if (a.spec->sink == Sink::ImageSrc)\n'
     '            return on + e.var + ".set_source(" + ex(*a.value, member) + ");";\n'
     '\n'
     '        // Drag.active: a call, so a drag starts and ends the moment the binding\n'
     '        // says it does rather than at the next frame that happens to look.\n'
     '        if (a.spec->sink == Sink::DragActive)\n'
     '            return write_value(a.spec, e, *a.value, nullptr, "", member);\n'),

    # ---- and in the constructor ---------------------------------------------------
    ('        if (a.spec->sink == Sink::PolicyEnum)\n',
     '        if (a.spec->sink == Sink::DragActive)\n'
     '        {\n'
     '            o << "    " << write_value(a.spec, e, *a.value, nullptr, "", Ek{}) << "\\n";\n'
     '            return;\n'
     '        }\n'
     '\n'
     '        if (a.spec->sink == Sink::PolicyEnum)\n'),

    # ---- the object Drag.* lives in ------------------------------------------------
    ('        // Layout.*, which the layouts read through Item::layout. Before the\n'
     '        // element\'s assignments, which write into it.\n'
     '        if (e.has_layout)\n'
     '            o << "    " << element_item(e, "") << ".layout = &" << e.var << "layout_;\\n";\n',
     '        // Layout.*, which the layouts read through Item::layout. Before the\n'
     '        // element\'s assignments, which write into it.\n'
     '        if (e.has_layout)\n'
     '            o << "    " << element_item(e, "") << ".layout = &" << e.var << "layout_;\\n";\n'
     '        if (e.has_drag)\n'
     '            o << "    " << element_item(e, "") << ".drag = &" << e.var << "drag_;\\n";\n'),

    ('                if (e->has_layout)\n'
     '                    o << "    dil::LayoutAttached " << e->var << "layout_;\\n";\n'
     '            }\n'
     '\n'
     '        // After the elements, so each goes before the item it is attached to.\n',
     '                if (e->has_layout)\n'
     '                    o << "    dil::LayoutAttached " << e->var << "layout_;\\n";\n'
     '                if (e->has_drag)\n'
     '                    o << "    dil::DragAttached " << e->var << "drag_;\\n";\n'
     '            }\n'
     '\n'
     '        // After the elements, so each goes before the item it is attached to.\n'),

    ('                    if (e->has_layout)\n'
     '                        o << "        dil::LayoutAttached " << e->var << "layout_;\\n";\n'
     '                }\n',
     '                    if (e->has_layout)\n'
     '                        o << "        dil::LayoutAttached " << e->var << "layout_;\\n";\n'
     '                    if (e->has_drag)\n'
     '                        o << "        dil::DragAttached " << e->var << "drag_;\\n";\n'
     '                }\n'),

    # ---- Drag.drop() and Drag.cancel() ------------------------------------------------
    ('        // A Timer\'s start, stop or restart.\n'
     '        if (e.callee == Callee::ElementMethod)\n'
     '            return k.of(e.ref_elem) + e.ref_elem->var + "." + e.text + "()";\n',
     '        // A Timer\'s start, stop or restart, or dropping what is being dragged.\n'
     '        if (e.callee == Callee::ElementMethod)\n'
     '        {\n'
     '            if (e.ref_what == \'D\')\n'
     '            {\n'
     '                const std::string it = element_item(*e.ref_elem, k.of(e.ref_elem));\n'
     '                return "dil::drag_" + e.text + "(" + it + ", *" + it + ".drag)";\n'
     '            }\n'
     '            return k.of(e.ref_elem) + e.ref_elem->var + "." + e.text + "()";\n'
     '        }\n'),

    # ---- an empty DropArea is 0 x 0 too -------------------------------------------------
    ('        if (e.kind != "Item" && e.kind != "MouseArea")\n'
     '            return;\n',
     '        if (e.kind != "Item" && e.kind != "MouseArea" && e.kind != "DropArea")\n'
     '            return;\n'),
])

patch('dil/CMakeLists.txt', [
    ('              "${DIL_ROOT}/runtime/dil_mousearea.cpp"\n',
     '              "${DIL_ROOT}/runtime/dil_mousearea.cpp"\n'
     '              "${DIL_ROOT}/runtime/dil_drop.cpp"\n'),
])

patch('dil/preview/CMakeLists.txt', [
    ('    "${DIL_DIR}/runtime/dil_mousearea.cpp" # MouseArea, the one input element that is an Item\n',
     '    "${DIL_DIR}/runtime/dil_mousearea.cpp" # MouseArea, the one input element that is an Item\n'
     '    "${DIL_DIR}/runtime/dil_drop.cpp"      # Drag and DropArea\n'),
])

patch('tests/runtime-input/input-test.ps1', [
    ("'dil_wheel.cpp', 'dil_mousearea.cpp', 'dil_item.cpp',\n",
     "'dil_wheel.cpp', 'dil_mousearea.cpp', 'dil_drop.cpp', 'dil_item.cpp',\n"),
])
