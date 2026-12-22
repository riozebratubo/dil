#!/usr/bin/env python3
"""v8 stage 4, sema fix: an AnchorAnimation or a ParentAnimation in a
positioner's transition is told once, where it belongs, rather than twice.
Applied once; see patch.py.
"""
from patch import edit

edit("dil/compiler/dil_sema.cpp", """            bool ok = false;
            for (const char* k : kPlayable)
                ok = ok || e.kind == k;
            if (!ok)""", """            bool ok = e.kind == "AnchorAnimation" || e.kind == "ParentAnimation";   // said above
            for (const char* k : kPlayable)
                ok = ok || e.kind == k;
            if (!ok)""")
