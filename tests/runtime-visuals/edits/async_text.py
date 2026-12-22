import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

old = '                text: "big {huge.naturalWidth} x {huge.naturalHeight} px, status {huge.status} ({huge.status == 1 ? ' + chr(92) + '"ready' + chr(92) + '" : huge.status == 2 ? ' + chr(92) + '"loading' + chr(92) + '" : ' + chr(92) + '"other' + chr(92) + '"}), decoded off the frame thread"'
new = '                text: "big {huge.naturalWidth} x {huge.naturalHeight} px, status {huge.status} (2 loading, 1 ready), decoded off the frame thread in {huge.decodedIn} frames"'
edit('ui/main_screen.dil', old, new)
print('ok')
