"""v10 stage 3: a scroll bar takes its colours from the style.

The bar is a runtime element, not a control written in DIL, so what gives it
the theme's colours is dilc: a ScrollBar or a ScrollIndicator that was not
given `color`, `pressedColor` or `trackColor` is given a binding to the Theme's
instead -- only in a UI that has a Theme at all, which is one that uses the
controls."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patchlib import Patch

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
C = os.path.join(ROOT, 'dil', 'compiler')

p = Patch(os.path.join(C, 'dil_sema.cpp'))
p.rep(r'''        check_root_names(c);
        check_slots(c, info);''', r'''        check_root_names(c);
        check_slots(c, info);
        theme_scroll_bars(c, info);''')

p.rep(r'''    // v10: a component's own slots name containers it holds, and an instance
    // gives each at most one element.''', r'''    // v10: what a scroll bar is drawn with, when the screen did not say and the
    // style has a Theme to say it instead. Written as bindings, so switching
    // light and dark recolours the bars with everything else.
    void theme_scroll_bars(Component& c, Info& info)
    {
        const GlobalDecl* theme = find_global("Theme");
        if (!theme)
            return;

        static const char* const kPairs[][2] = {
            { "color",        "scrollBarColor"        },
            { "pressedColor", "scrollBarPressedColor" },
            { "trackColor",   "scrollBarTrackColor"   },
        };

        for (Element* e : info.elements)
        {
            const std::string& k = e->kind;
            if (k != "ScrollBar" && k != "ScrollIndicator")
                continue;
            for (const auto& pair : kPairs)
            {
                bool has = false;
                for (const Assignment& a : e->props)
                    has = has || a.name == pair[0];
                if (has)
                    continue;
                bool known = false;
                for (const PropDecl& tp : theme->props)
                    known = known || tp.name == pair[1];
                if (!known)
                    continue;

                Assignment a;
                a.loc  = e->loc;
                a.name = pair[0];
                a.value = std::make_unique<Expr>();
                a.value->kind = ExprKind::Member;
                a.value->loc  = e->loc;
                a.value->text = pair[1];
                auto base = std::make_unique<Expr>();
                base->kind = ExprKind::Ident;
                base->loc  = e->loc;
                base->text = "Theme";
                a.value->a.push_back(std::move(base));
                e->props.push_back(std::move(a));
            }
        }
        (void)c;
    }

    // v10: a component's own slots name containers it holds, and an instance
    // gives each at most one element.''')
p.save()
print('ok')
