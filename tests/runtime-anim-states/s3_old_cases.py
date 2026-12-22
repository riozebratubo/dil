#!/usr/bin/env python3
"""v8 stage 3: the earlier suites' cases where v8.3 changed the answer.

  - v2.5's err_state_component_prop tested a limit v8.3 lifts (its README said
    so): a state may now change a component property. It becomes an ok case.
  - The messages for an unknown assigned state and an anchor line in a state
    keep their v2.5/v5 wording, with v8's advice after it.
"""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patch import edit

edit("tests/runtime-anim/cases/err_state_component_prop.dil", '''// expect: a state changes elements' properties
Screen : VerticalLayout {''', '''// expect: ok
// Until v8.3 this was an error: a state changed element properties only.
Screen : VerticalLayout {''')

S = "dil/compiler/dil_sema.cpp"
edit(S, '''            if (!st)
            {
                d_.error(v.loc, "there is no state '" + v.text + "' to assign");
                return;
            }''', '''            if (!st)
            {
                d_.error(v.loc, (m.owner == env.comp->root.get() ? env.comp->name
                                                                  : "this StateGroup") +
                                " has no state '" + v.text + "'");
                return;
            }''')
edit(S, '''        if (spec->sink == Sink::Anchor)
        {
            d_.error(ch.loc, "'" + name + "' is an anchor line; lines change with AnchorChanges");
            return false;
        }''', '''        if (spec->sink == Sink::Anchor)
        {
            d_.error(ch.loc, "'" + name + "' cannot be changed by a state as a property: an anchor "
                             "line changes with AnchorChanges");
            return false;
        }''')
