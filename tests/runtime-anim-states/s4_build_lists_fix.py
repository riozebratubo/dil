#!/usr/bin/env python3
"""v8 stage 4, build lists fix: s4_runtime.py copied the line naming
dil_behavior.cpp for each new file, closing parenthesis and comment included.
Applied once; see patch.py.
"""
from patch import edit

edit("dil/CMakeLists.txt", '''              "${DIL_ROOT}/runtime/dil_behavior.cpp")
              "${DIL_ROOT}/runtime/dil_anim_anchor.cpp")
              "${DIL_ROOT}/runtime/dil_anim_parent.cpp")
              "${DIL_ROOT}/runtime/dil_view_transition.cpp")
''', '''              "${DIL_ROOT}/runtime/dil_behavior.cpp"
              "${DIL_ROOT}/runtime/dil_anim_anchor.cpp"
              "${DIL_ROOT}/runtime/dil_anim_parent.cpp"
              "${DIL_ROOT}/runtime/dil_view_transition.cpp")
''')

edit("dil/preview/CMakeLists.txt", '''    "${DIL_DIR}/runtime/dil_behavior.cpp"  # a Behavior's animation tree
    "${DIL_DIR}/runtime/dil_anim_anchor.cpp"  # a Behavior's animation tree
    "${DIL_DIR}/runtime/dil_anim_parent.cpp"  # a Behavior's animation tree
    "${DIL_DIR}/runtime/dil_view_transition.cpp"  # a Behavior's animation tree
''', '''    "${DIL_DIR}/runtime/dil_behavior.cpp"  # a Behavior's animation tree
    "${DIL_DIR}/runtime/dil_anim_anchor.cpp"      # AnchorAnimation
    "${DIL_DIR}/runtime/dil_anim_parent.cpp"      # ParentAnimation
    "${DIL_DIR}/runtime/dil_view_transition.cpp"  # a positioner's add, move, populate
''')
