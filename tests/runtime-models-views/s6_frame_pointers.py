"""v9 stage 6 investigation: builds the app with frame pointers, so simpleperf
can record call graphs (`python tests/runtime-models-views/s6_frame_pointers.py on`), and back
to the size-first flags (`... off`)."""
import sys

PATH = 'CMakeLists.txt'
s = open(PATH, encoding='utf-8').read()
want = sys.argv[1] if len(sys.argv) > 1 else 'on'
a, b = ('    -fomit-frame-pointer\n    -fmerge-all-constants', '    -fno-omit-frame-pointer -mno-omit-leaf-frame-pointer\n    -fmerge-all-constants')
if want == 'on' and a in s:
    s = s.replace(a, b)
elif want == 'off' and b in s:
    s = s.replace(b, a)
open(PATH, 'w', encoding='utf-8', newline='\n').write(s)
print('frame pointers', want)
