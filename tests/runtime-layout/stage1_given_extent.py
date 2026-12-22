# v5 stage 1: an extent that was given a length does not depend on content.
#
# The layout model linked every element's measured size to its content size.
# For `height: 60` that is not what the runtime does -- an affine extent is
# frac * available + offset, clamped, and never looks inside -- and it made a
# child placed from its parent's height (`y: parent.height - 20`) look like a
# cycle through the parent's content. Free placement makes that pattern common,
# so the model now leaves the edge out when the length is fixed in form.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import patch

patch('dil/compiler/dil_sema.cpp', [
('''    static void add_content(Graph& g, int from, const Element& e)
    {''',
'''    // Whether measuring an element's extent on one axis ignores its content:
    // it was given a length, `height: 60` or `width: 50% - 8`, rather than
    // `content`, `fill` or nothing. A handler or an animation writes a length
    // too, so that keeps it; a state might change the mode, so that does not.
    static bool given_extent(const Element& e, bool horizontal)
    {
        const char* const name = horizontal ? "width" : "height";
        const Assignment* a    = find_assignment(e, name);
        if (!a || !a->value || a->size_mode != SizeMode::Affine)
            return false;
        return state_slot_of(e, name) < 0;
    }

    static void add_content(Graph& g, int from, const Element& e)
    {'''),
('''            add_inputs(g, N(MW), e, true);
            g.edge(N(MW), N(AVW));
            g.edge(N(MW), N(CW));

            add_inputs(g, N(MH), e, false);
            g.edge(N(MH), N(AVH));
            g.edge(N(MH), N(AVW));   // wrapping text is taller when narrower
            g.edge(N(MH), N(CH));
''',
'''            add_inputs(g, N(MW), e, true);
            g.edge(N(MW), N(AVW));
            if (!given_extent(e, true))
                g.edge(N(MW), N(CW));

            add_inputs(g, N(MH), e, false);
            g.edge(N(MH), N(AVH));
            g.edge(N(MH), N(AVW));   // wrapping text is taller when narrower
            if (!given_extent(e, false))
                g.edge(N(MH), N(CH));
'''),
])
