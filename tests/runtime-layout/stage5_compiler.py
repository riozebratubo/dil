# v5 stage 5, compiler: LayoutMirroring and layoutDirection on the layouts.
#
# LayoutMirroring.enabled and childrenInherit are attached to any element and
# go straight into dil::Item's fields; a layout and a GridLayout take
# layoutDirection as the positioners already do. Mirroring can turn a child's
# position over, so in the layout model every child's position reads the
# mirroring settings of itself and of everything above it. The generated
# layout() hands the root nothing to inherit before arranging it.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import patch

S = 'dil/compiler/dil_sema.cpp'
patch(S, [
(r'''const PropSpec kAnchors[] = {
''',
r'''// LayoutMirroring.*, on any element: mirrors its anchors and, on a layout or a
// positioner, where it puts its children; childrenInherit hands that down to
// everything beneath that does not say otherwise.
const PropSpec kMirroring[] = {
    { "LayoutMirroring.enabled",         TypeKind::Bool, false, true, Sink::Field, "mirror"          },
    { "LayoutMirroring.childrenInherit", TypeKind::Bool, false, true, Sink::Field, "mirror_children" },
};

const PropSpec kAnchors[] = {
'''),
(r'''    if (const PropSpec* p = look(kAnchors, name)) return p;
''',
r'''    if (const PropSpec* p = look(kAnchors, name)) return p;
    if (const PropSpec* p = look(kMirroring, name)) return p;
'''),
(r'''    for (const PropSpec& p : kAnchors)
        if (&p == spec)
            return true;
    return false;
''',
r'''    for (const PropSpec& p : kAnchors)
        if (&p == spec)
            return true;
    for (const PropSpec& p : kMirroring)
        if (&p == spec)
            return true;
    return false;
'''),
(r'''           n.compare(0, 7, "Layout.") == 0 || n.compare(0, 8, "anchors.") == 0;
''',
r'''           n.compare(0, 7, "Layout.") == 0 || n.compare(0, 8, "anchors.") == 0 ||
           n.compare(0, 16, "LayoutMirroring.") == 0;
'''),
(r'''const PropSpec kBoxLayout[] = {
''',
r'''const PropSpec kBoxLayout[] = {
    { "layoutDirection", TypeKind::String, false, true, Sink::DirEnum, "right_to_left" },
'''),
(r'''const PropSpec kGridLayout[] = {
''',
r'''const PropSpec kGridLayout[] = {
    { "layoutDirection", TypeKind::String, false, true, Sink::DirEnum, "right_to_left" },
'''),
(r'''        if (name.compare(0, 7, "Layout.") == 0)
            el.has_layout = true;
''',
r'''        if (name.compare(0, 7, "Layout.") == 0)
            el.has_layout = true;

        // Three-valued at run time as well: not written, true, false.
        if (name == "LayoutMirroring.enabled")
        {
            d_.error(e.loc, "'" + name + "' cannot be read");
            e.type = Type::Unknown;
            return true;
        }
'''),
(r'''        if (name.find('.') != std::string::npos && !islower((unsigned char)name[0]))
        {
            d_.error(loc, "'" + name.substr(0, name.find('.')) + "' attaches nothing; DIL's "
                          "attached properties are Layout.*");
            return;
        }
''',
r'''        if (name.compare(0, 16, "LayoutMirroring.") == 0)
        {
            d_.error(loc, "there is no '" + name + "'; LayoutMirroring has enabled and "
                          "childrenInherit");
            return;
        }
        if (name.find('.') != std::string::npos && !islower((unsigned char)name[0]))
        {
            d_.error(loc, "'" + name.substr(0, name.find('.')) + "' attaches nothing; DIL's "
                          "attached properties are Layout.* and LayoutMirroring.*");
            return;
        }
'''),
(r'''            auto P = [&](Node k) { return g.node(*p, k); };
''',
r'''            auto P = [&](Node k) { return g.node(*p, k); };

            // Mirroring can turn a child's position over, and whether it does is
            // decided by the child and by everything above it that hands
            // mirroring down.
            for (const Element* up = &e; up; up = up->parent)
                for (const char* name : { "LayoutMirroring.enabled", "LayoutMirroring.childrenInherit" })
                {
                    g.slot(N(RX), slot_of(*up, name));
                    g.slot(N(RX), state_slot_of(*up, name));
                }
'''),
])

patch('dil/compiler/dil_emit.cpp', [
(r'''             "    " << root << ".measure(c, con);\n"
             "    " << root << ".arrange(c, c.bounds);\n}\n";
''',
r'''             "    " << root << ".measure(c, con);\n"
             "    " << root << ".resolve_mirror(false, false);   // nothing above the root hands anything down\n"
             "    " << root << ".arrange(c, c.bounds);\n}\n";
'''),
])
