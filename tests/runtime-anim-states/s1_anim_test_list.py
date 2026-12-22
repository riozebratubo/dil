#!/usr/bin/env python3
"""v8 stage 1: v2.5's anim-test also compiles the easing library."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patch import edit

edit("tests/runtime-anim/anim-test.ps1",
r"""$srcs = @((Join-Path $here 'anim-test.cpp'), (Join-Path $root 'dil\runtime\dil_anim.cpp'))""",
r"""$srcs = @((Join-Path $here 'anim-test.cpp'), (Join-Path $root 'dil\runtime\dil_anim.cpp'),
          (Join-Path $root 'dil\runtime\dil_easing.cpp'))""")
