#!/usr/bin/env python3
"""v8 stage 4, sema fix: a positioner's transition is not one that has to sit
beside states. Applied once; see patch.py.
"""
from patch import edit

edit("dil/compiler/dil_sema.cpp", """            if (e->kind == "Transition" && e->parent && e->parent->machine < 0)""",
     """            if (e->kind == "Transition" && !e->view_role && e->parent && e->parent->machine < 0)""")
