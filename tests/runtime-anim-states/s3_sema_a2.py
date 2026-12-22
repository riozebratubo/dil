#!/usr/bin/env python3
"""v8 stage 3, sema part A fix: a state's name in a machine's `when` chain is
typed before anything else is tried, so a StateGroup's state that shares a
property's name still means the state."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patch import edit

S = "dil/compiler/dil_sema.cpp"
edit(S, '''        // A state's name inside a `when` chain sema built: already a value.
        if (e.ref == Ref::EnumValue && e.type.kind == TypeKind::Enum)
            return e.type;''', '''        // A state's name inside a `when` chain sema built, or one a string
        // named: a value of that machine's enum.
        if (e.ref == Ref::EnumValue)
        {
            if (e.type.kind == TypeKind::Enum)
                return e.type;
            if (env.info)
                for (const StateMachine& m : env.info->machines)
                {
                    const auto en = enums_.find(m.enum_name);
                    if (en != enums_.end() && m.prop && m.prop->init && chain_holds(*m.prop->init, &e))
                        return e.type = enum_type(*en->second);
                }
            e.ref = Ref::None;
        }''')
edit(S, '''        // A state's name in a `when` chain sema built, typed once the enums
        // exist: the machine's.
        if (e.ref == Ref::EnumValue && env.info)
            for (const StateMachine& m : env.info->machines)
            {
                const auto en = enums_.find(m.enum_name);
                if (en == enums_.end() || !m.prop || !m.prop->init)
                    continue;
                for (const EnumItem& it : en->second->items)
                    if (it.name == e.text && chain_holds(*m.prop->init, &e))
                        return e.type = enum_type(*en->second);
            }

''', '')
