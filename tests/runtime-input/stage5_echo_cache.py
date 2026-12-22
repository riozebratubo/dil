# v6 stage 5: what a TextInput shows is cached, and a binding that writes only
# echoMode or passwordCharacter -- a "show password" toggle -- must still change
# it. The cache remembers what it was made with.
#
#   python tests/runtime-input/stage5_echo_cache.py
from patchlib import patch

patch('dil/runtime/dil_textinput.cpp', [
    ("    if (!shown_dirty_)\n"
     "        return shown_;\n"
     "    shown_dirty_ = false;\n"
     "    xs_px_       = -1.0f;\n",
     "    if (!shown_dirty_ && shown_echo_ == echo_mode && shown_mask_ == password_character)\n"
     "        return shown_;\n"
     "    shown_dirty_ = false;\n"
     "    shown_echo_  = echo_mode;\n"
     "    shown_mask_  = password_character;\n"
     "    xs_px_       = -1.0f;\n"),
])
patch('dil/runtime/dil_text_edit.h', [
    ("    mutable bool               shown_dirty_ = true;\n",
     "    mutable bool               shown_dirty_ = true;\n"
     "    mutable EchoMode           shown_echo_  = EchoMode::Normal;   // what shown_ was made with\n"
     "    mutable std::string        shown_mask_;\n"),
])
patch('tests/runtime-input/text-test.cpp', [
    ("    w.key(root, 'A', ControlModifier);\n"
     "    dil::g_clip = \"kept\";\n",
     "    t.echo_mode = dil::TextInput::EchoMode::Normal;\n"
     "    check_str(t.display_text(), \"secret\", \"echo: echoMode alone changes what shows\");\n"
     "    t.echo_mode = dil::TextInput::EchoMode::Password;\n"
     "    t.password_character = \"*\";\n"
     "    check_str(t.display_text(), \"******\", \"echo: passwordCharacter\");\n"
     "    t.password_character.clear();\n"
     "    w.key(root, 'A', ControlModifier);\n"
     "    dil::g_clip = \"kept\";\n"),
])
