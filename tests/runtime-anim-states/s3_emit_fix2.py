#!/usr/bin/env python3
"""v8 stage 3 fix: a native block's element references skip what has no member.

A StateGroup (and every other pseudo element) has an id but no member and no
runtime class, so element_refs() built a std::string from a null pointer and
dilc crashed on any screen with native code and an id'd StateGroup.
Applied once; see patch.py.
"""
from patch import edit

edit("dil/compiler/dil_emit.cpp", """        for (const Element* e : info.elements)
            if (!e->id.empty())
                o << "    [[maybe_unused]] " << k << element_type(*e) << "& " << e->id""",
"""        for (const Element* e : info.elements)
            if (!e->id.empty() && !e->pseudo)
                o << "    [[maybe_unused]] " << k << element_type(*e) << "& " << e->id""")
