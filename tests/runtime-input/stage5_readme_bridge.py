# v6 done: the README's keyboard section still spoke of stage 5's input method
# bridge as to come.
#
#   python tests/runtime-input/stage5_readme_bridge.py
from patchlib import patch

patch('dil/README.md', [
    ("Back closes the keyboard. Until stage 5's input method bridge, `text` is what a\n"
     "US keyboard types; an editor with focus hears the input method instead.\n",
     "Back closes the keyboard. A hardware key's `text` is what a US keyboard types; an\n"
     "editor with focus hears the input method instead.\n"),
])
