#!/usr/bin/env python3
"""v8 stage 2: dil_behavior.cpp, dil_anim_spring.cpp and dil_anim_smoothed.cpp
join every build list, and v8's runtime test compiles them."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patch import edit

edit("dil/CMakeLists.txt", '''              "${DIL_ROOT}/runtime/dil_anim_action.cpp")''',
'''              "${DIL_ROOT}/runtime/dil_anim_action.cpp"
              "${DIL_ROOT}/runtime/dil_anim_spring.cpp"
              "${DIL_ROOT}/runtime/dil_anim_smoothed.cpp"
              "${DIL_ROOT}/runtime/dil_behavior.cpp")''')

edit("dil/preview/CMakeLists.txt",
'''    "${DIL_DIR}/runtime/dil_anim_action.cpp" # PauseAnimation, PropertyAction, ScriptAction''',
'''    "${DIL_DIR}/runtime/dil_anim_action.cpp" # PauseAnimation, PropertyAction, ScriptAction
    "${DIL_DIR}/runtime/dil_anim_spring.cpp" # SpringAnimation
    "${DIL_DIR}/runtime/dil_anim_smoothed.cpp" # SmoothedAnimation
    "${DIL_DIR}/runtime/dil_behavior.cpp"  # a Behavior's animation tree''')

edit("tests/runtime-anim-states/anim-elements-test.ps1",
'''        (@('dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property', 'dil_anim_action') |''',
'''        (@('dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property', 'dil_anim_action',
           'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior', 'dil_anim') |''')

edit("tests/runtime-anim/anim-test.ps1",
r"""$srcs = @((Join-Path $here 'anim-test.cpp'), (Join-Path $root 'dil\runtime\dil_anim.cpp'),
          (Join-Path $root 'dil\runtime\dil_easing.cpp'))""",
r"""$srcs = @((Join-Path $here 'anim-test.cpp'), (Join-Path $root 'dil\runtime\dil_anim.cpp'),
          (Join-Path $root 'dil\runtime\dil_easing.cpp'))
# dil_anim.h brings the animation elements in with it; the test links none of them.""")
