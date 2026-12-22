# v5 stage 1, demo: the page layout must not clip, or the badge reaching past
# the card's corner is cut off -- layouts clip by default, Items do not.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import patch
patch('ui/main_screen.dil', [(
    "        id: positioning\n        visible: root.page == 1\n",
    "        id: positioning\n        visible: root.page == 1\n"
    "        clip: false   // the badge over the card's corner reaches past it\n")])
