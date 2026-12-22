#!/usr/bin/env python3
"""v8 stage 4, emitter fix: what an animation in a positioner's transition moves
is the item's run, which nothing reads, so it has no reader mask. Applied once;
see patch.py.
"""
from patch import edit

edit("dil/compiler/dil_emit.cpp", """                if (r.inst || r.behavior || r.ov >= 0)
                    continue;   // its setter, or the component's step, does this""",
     """                if (r.inst || r.behavior || r.ov >= 0 || r.view >= 0)
                    continue;   // its setter, or the component's step, does this""")
