#!/usr/bin/env python3
"""v8 stage 1: the new runtime translation units join every build list."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patch import edit

edit("dil/CMakeLists.txt", '''              "${DIL_ROOT}/runtime/dil_anim.cpp")''',
'''              "${DIL_ROOT}/runtime/dil_anim.cpp"
              "${DIL_ROOT}/runtime/dil_easing.cpp"
              "${DIL_ROOT}/runtime/dil_animation.cpp"
              "${DIL_ROOT}/runtime/dil_anim_group.cpp"
              "${DIL_ROOT}/runtime/dil_anim_property.cpp"
              "${DIL_ROOT}/runtime/dil_anim_action.cpp")''')

edit("dil/preview/CMakeLists.txt",
'''    "${DIL_DIR}/runtime/dil_anim.cpp"      # easing curves, linked only when something animates''',
'''    "${DIL_DIR}/runtime/dil_anim.cpp"      # `animate`, linked only when something animates
    "${DIL_DIR}/runtime/dil_easing.cpp"    # every easing curve
    "${DIL_DIR}/runtime/dil_animation.cpp" # the animation elements' clock
    "${DIL_DIR}/runtime/dil_anim_group.cpp" # SequentialAnimation, ParallelAnimation
    "${DIL_DIR}/runtime/dil_anim_property.cpp" # NumberAnimation, ColorAnimation, RotationAnimation
    "${DIL_DIR}/runtime/dil_anim_action.cpp" # PauseAnimation, PropertyAction, ScriptAction''')

# (anim-test.ps1 moved to s1_anim_test_list.py)
if False: edit("tests/runtime-anim/anim-test.ps1",
'''$srcs = @((Join-Path $here 'anim-test.cpp'), (Join-Path $root 'dil\runtime\dil_anim.cpp'))''',
'''$srcs = @((Join-Path $here 'anim-test.cpp'), (Join-Path $root 'dil\runtime\dil_anim.cpp'),
          (Join-Path $root 'dil\runtime\dil_easing.cpp'))''')
