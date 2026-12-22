# v5: --tap and --tap-delay in dil-preview's usage text.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import patch
patch('dil/preview/dil_preview.cpp', [(
    '        "  --scroll <id>=<dp>     move a ScrollView, as a drag would; repeatable\\n"\n',
    '        "  --scroll <id>=<dp>     move a ScrollView, as a drag would; repeatable\\n"\n'
    '        "  --tap <x>,<y>          tap there, in device px, as a finger would; repeatable\\n"\n'
    '        "  --tap-delay <s>        wait before the first --tap (default 0.25)\\n"\n')])
