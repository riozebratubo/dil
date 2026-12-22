# v6 stage 2: the new runtime translation units, everywhere the runtime is listed.
#
#   python tests/runtime-input/stage2_build.py
from patchlib import patch

patch('dil/CMakeLists.txt', [
    ('              "${DIL_ROOT}/runtime/dil_tap.cpp"\n',
     '              "${DIL_ROOT}/runtime/dil_tap.cpp"\n'
     '              "${DIL_ROOT}/runtime/dil_drag.cpp"\n'
     '              "${DIL_ROOT}/runtime/dil_pinch.cpp"\n'
     '              "${DIL_ROOT}/runtime/dil_wheel.cpp"\n'
     '              "${DIL_ROOT}/runtime/dil_mousearea.cpp"\n'),
])

patch('dil/preview/CMakeLists.txt', [
    ('    "${DIL_DIR}/runtime/dil_tap.cpp"       # TapHandler, and so onClicked\n',
     '    "${DIL_DIR}/runtime/dil_tap.cpp"       # TapHandler, and so onClicked\n'
     '    "${DIL_DIR}/runtime/dil_drag.cpp"      # DragHandler\n'
     '    "${DIL_DIR}/runtime/dil_pinch.cpp"     # PinchHandler\n'
     '    "${DIL_DIR}/runtime/dil_wheel.cpp"     # WheelHandler and HoverHandler\n'
     '    "${DIL_DIR}/runtime/dil_mousearea.cpp" # MouseArea, the one input element that is an Item\n'),
])

# The two runtime tests compile the runtime themselves.
patch('tests/runtime-input/input-test.ps1', [
    ("@('dil.cpp', 'dil_input.cpp', 'dil_tap.cpp', 'dil_item.cpp',\n",
     "@('dil.cpp', 'dil_input.cpp', 'dil_tap.cpp', 'dil_drag.cpp', 'dil_pinch.cpp',\n"
     "                                 'dil_wheel.cpp', 'dil_mousearea.cpp', 'dil_item.cpp',\n"),
])

patch('tests/runtime-layout/layout-test.ps1', [
    ("@('dil.cpp', 'dil_input.cpp', 'dil_tap.cpp', 'dil_item.cpp', ",
     "@('dil.cpp', 'dil_input.cpp', 'dil_tap.cpp', 'dil_drag.cpp', 'dil_pinch.cpp',\n"
     "                                 'dil_wheel.cpp', 'dil_mousearea.cpp', 'dil_item.cpp', "),
])
