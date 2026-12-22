# v6 stage 1, the Android host: every pointer of a motion event reaches DIL.
#
#   python tests/runtime-input/stage1_android.py
#
# imgui_impl_android maps touch onto a single mouse, so DIL is handed the event
# as well, by dil::android::forward_motion(). A press landing on an ImGui window
# other than DIL's own -- the "Gallery" button over the DIL screen -- is turned
# away, so the button and whatever lies under it do not both react.
from patchlib import patch

patch('dil/support/dil_android.h', [
    ('#include <android/native_activity.h>\n',
     '#include <android/input.h>\n#include <android/native_activity.h>\n'),
    ('// The ImGui main viewport minus the insets.',
     '// Hands a motion event to DIL: every pointer, as dil::input presses, moves and\n'
     '// releases, with the tool type as the device; a mouse wheel as a wheel. Call it\n'
     '// from the app\'s input callback, alongside whatever else handles the event.\n'
     '// `accept_press`, when given, can turn a press away -- one landing on something\n'
     '// the host draws over DIL -- and then that pointer\'s moves and release go\n'
     '// nowhere either. Anything that is not a motion event is ignored.\n'
     'void forward_motion(const AInputEvent* event, bool (*accept_press)(float x, float y) = nullptr);\n'
     '\n'
     '// The ImGui main viewport minus the insets.'),
])

patch('dil/support/dil_android.cpp', [
    ('Rect safe_area()\n{\n',
     'namespace {\n'
     '\n'
     'PointerDevice device_of(const AInputEvent* e, size_t i)\n'
     '{\n'
     '    switch (AMotionEvent_getToolType(e, i))\n'
     '    {\n'
     '    case AMOTION_EVENT_TOOL_TYPE_MOUSE:  return PointerDevice::Mouse;\n'
     '    case AMOTION_EVENT_TOOL_TYPE_STYLUS:\n'
     '    case AMOTION_EVENT_TOOL_TYPE_ERASER: return PointerDevice::Stylus;\n'
     '    default:                             return PointerDevice::Touch;\n'
     '    }\n'
     '}\n'
     '\n'
     '// The button a mouse press or release is about; a finger is the left one.\n'
     'uint8_t button_of(const AInputEvent* e)\n'
     '{\n'
     '    const int32_t b = AMotionEvent_getButtonState(e);\n'
     '    if (b & AMOTION_EVENT_BUTTON_SECONDARY) return kRightButton;\n'
     '    if (b & AMOTION_EVENT_BUTTON_TERTIARY)  return kMiddleButton;\n'
     '    return kLeftButton;\n'
     '}\n'
     '\n'
     '} // namespace\n'
     '\n'
     'void forward_motion(const AInputEvent* e, bool (*accept_press)(float x, float y))\n'
     '{\n'
     '    if (AInputEvent_getType(e) != AINPUT_EVENT_TYPE_MOTION)\n'
     '        return;\n'
     '\n'
     '    const int32_t action = AMotionEvent_getAction(e);\n'
     '    const int32_t masked = action & AMOTION_EVENT_ACTION_MASK;\n'
     '    const size_t  index  = (size_t)((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>\n'
     '                                    AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);\n'
     '    const double  t      = (double)AMotionEvent_getEventTime(e) / 1.0e9;\n'
     '\n'
     '    switch (masked)\n'
     '    {\n'
     '    case AMOTION_EVENT_ACTION_DOWN:\n'
     '    case AMOTION_EVENT_ACTION_POINTER_DOWN:\n'
     '    {\n'
     '        const size_t i = masked == AMOTION_EVENT_ACTION_DOWN ? 0 : index;\n'
     '        const float  x = AMotionEvent_getX(e, i);\n'
     '        const float  y = AMotionEvent_getY(e, i);\n'
     '        if (accept_press && !accept_press(x, y))\n'
     '            return;\n'
     '        input::press(AMotionEvent_getPointerId(e, i), x, y, t, device_of(e, i), button_of(e),\n'
     '                     AMotionEvent_getPressure(e, i));\n'
     '        return;\n'
     '    }\n'
     '\n'
     '    case AMOTION_EVENT_ACTION_MOVE:\n'
     '        // Only where each pointer is now: the history batched with it would\n'
     '        // only sharpen a velocity the latest samples already give.\n'
     '        for (size_t i = 0; i < AMotionEvent_getPointerCount(e); ++i)\n'
     '            input::move(AMotionEvent_getPointerId(e, i), AMotionEvent_getX(e, i),\n'
     '                        AMotionEvent_getY(e, i), t, device_of(e, i),\n'
     '                        AMotionEvent_getPressure(e, i));\n'
     '        return;\n'
     '\n'
     '    case AMOTION_EVENT_ACTION_UP:\n'
     '    case AMOTION_EVENT_ACTION_POINTER_UP:\n'
     '    {\n'
     '        const size_t i = masked == AMOTION_EVENT_ACTION_UP ? 0 : index;\n'
     '        input::release(AMotionEvent_getPointerId(e, i), AMotionEvent_getX(e, i),\n'
     '                       AMotionEvent_getY(e, i), t, device_of(e, i), button_of(e));\n'
     '        return;\n'
     '    }\n'
     '\n'
     '    case AMOTION_EVENT_ACTION_CANCEL:\n'
     '        input::cancel(t);\n'
     '        return;\n'
     '\n'
     '    case AMOTION_EVENT_ACTION_SCROLL:\n'
     '        // Android\'s axes already point DIL\'s way: vertical positive away from\n'
     '        // the user, horizontal positive to the right.\n'
     '        input::wheel(AMotionEvent_getX(e, 0), AMotionEvent_getY(e, 0),\n'
     '                     AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_HSCROLL, 0),\n'
     '                     AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_VSCROLL, 0), t);\n'
     '        return;\n'
     '\n'
     '    default:\n'
     '        return;   // hover arrives with HoverHandler\n'
     '    }\n'
     '}\n'
     '\n'
     'Rect safe_area()\n{\n'),
])

patch('src/main.cpp', [
    ('void OnDilTapped(void*, int taps)\n',
     '// A press belongs to DIL unless an ImGui window other than DIL\'s own is on top\n'
     '// of it there: the "Gallery" button floats over the DIL screen. Asked between\n'
     '// frames, so it answers with the windows of the frame last drawn.\n'
     'bool DilOwnsPress(float x, float y)\n'
     '{\n'
     '    ImGuiWindow* hovered      = nullptr;\n'
     '    ImGuiWindow* under_moving = nullptr;\n'
     '    ImGui::FindHoveredWindowEx(ImVec2(x, y), false, &hovered, &under_moving);\n'
     '    return hovered == nullptr || strcmp(hovered->Name, "##dil") == 0;\n'
     '}\n'
     '\n'
     'void OnDilTapped(void*, int taps)\n'),

    ('    if (ImGui::Button("Gallery"))\n'
     '        g.show_dil = false;\n',
     '    if (ImGui::Button("Gallery"))\n'
     '    {\n'
     '        g.show_dil = false;\n'
     '        dil::input::reset();   // a finger still down is nobody\'s now\n'
     '    }\n'),

    ('int32_t OnInputEvent(android_app*, AInputEvent* event)\n'
     '{\n'
     '    if (!g.ready)\n'
     '        return 0;\n',
     'int32_t OnInputEvent(android_app*, AInputEvent* event)\n'
     '{\n'
     '    if (!g.ready)\n'
     '        return 0;\n'
     '\n'
     '    // Every pointer to DIL while its screen is up; ImGui below still gets the\n'
     '    // first one as its mouse, which is what the "Gallery" button needs.\n'
     '    if (g.show_dil)\n'
     '        dil::android::forward_motion(event, &DilOwnsPress);\n'),
])
